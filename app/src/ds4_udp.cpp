// Vitox 0.4: the DS4 bridge is compiled only with VITOX_DS4=1 (it ships later; ds4_stub.cpp stands in)
#if VITOX_DS4
// Vitox 0.3.1.0: the UDP transport of the DS4 bridge (ds4_bridge.h, docs/ds4-bridge-protocol.md).
// One thread, one socket on UDP 47411: DISCOVER broadcasts (automatic mode, or when the Settings page asks), the
// SUBSCRIBE lease every second, PING every second, and every received STATE decoded and handed to the sink at once
// (latest state wins: nothing is queued). The per-packet path does no allocation and takes no lock.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <winsock2.h>
#include <ws2tcpip.h>

#include "common.h"
#include "ds4_bridge.h"
#include "ds4_protocol.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Networking.Connectivity.h>
#include <winrt/Windows.Networking.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <chrono>
#include <mutex>
#include <thread>

#pragma comment(lib, "ws2_32.lib")

namespace vitox::ds4 {

namespace {

namespace P = ds4proto;

int64_t now_us() {
    return std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
}

std::string ip_text(const sockaddr_in &a) {
    char b[INET_ADDRSTRLEN] = {};
    inet_ntop(AF_INET, &a.sin_addr, b, sizeof(b));
    return b;
}

bool parse_ip(const std::string &s, in_addr &out) { return !s.empty() && inet_pton(AF_INET, s.c_str(), &out) == 1; }

// this console's IPv4 broadcast addresses (directed, from the prefix length) + 255.255.255.255
std::vector<in_addr> broadcast_targets() {
    std::vector<in_addr> out;
    in_addr all{};
    all.s_addr = INADDR_BROADCAST;
    out.push_back(all);
    try {
        using namespace winrt::Windows::Networking;
        for (const HostName &h : Connectivity::NetworkInformation::GetHostNames()) {
            if (h.Type() != HostNameType::Ipv4 || !h.IPInformation())
                continue;
            const auto prefix = h.IPInformation().PrefixLength();
            in_addr ip{};
            if (!prefix || !parse_ip(winrt::to_string(h.CanonicalName()), ip))
                continue;
            const unsigned bits = std::min<unsigned>(prefix.Value(), 32);
            if (bits == 0 || bits >= 31)
                continue;
            const uint32_t host = ntohl(ip.s_addr), mask = bits == 32 ? 0xFFFFFFFFu : ~((1u << (32 - bits)) - 1);
            in_addr b{};
            b.s_addr = htonl((host & mask) | ~mask);
            out.push_back(b);
        }
    } catch (...) {
    }
    return out;
}

class UdpTransport final : public Transport {
public:
    ~UdpTransport() override { stop(); }
    bool start(Sink *sink, const std::string &target) override {
        stop();
        sink_ = sink;
        {
            std::lock_guard<std::mutex> lock(m_);
            target_ = target;
            error_.clear();
            bridges_.clear();
        }
        target_changed_ = true;
        stop_ = false;
        running_ = true;
        thread_ = std::thread([this] { run(); });
        return true;
    }
    void stop() override {
        if (!thread_.joinable())
            return;
        stop_ = true;
        thread_.join();
        running_ = false;
    }
    void set_target(const std::string &target) override {
        std::lock_guard<std::mutex> lock(m_);
        if (target != target_) {
            target_ = target;
            target_changed_ = true;
        }
    }
    void rediscover() override { discover_now_ = true; }

    TransportStatus status() override {
        TransportStatus st;
        std::lock_guard<std::mutex> lock(m_);
        st.error = error_;
        st.target = sub_ip_;
        const double now = now_us() / 1e6;
        for (const Known &k : bridges_) {
            BridgeInfo b = k.info;
            b.age_s = now - k.seen_s;
            if (b.ip == sub_ip_)
                st.target_name = b.name;
            st.bridges.push_back(b);
        }
        st.rate_hz = rate_hz_;
        st.latency_ms = latency_ms_;
        st.rtt_ms = best_rtt_us_ >= 0 ? best_rtt_us_ / 1000.0f : -1.0f;
        st.packets = packets_;
        st.dropped = dropped_;
        st.lost = lost_;
        const int64_t last = last_state_us_.load();
        if (!running_)
            st.state = LinkState::Off;
        else if (!error_.empty())
            st.state = LinkState::Error;
        else if (sub_ip_.empty())
            st.state = LinkState::Searching;
        else if (!last || now_us() - last > 1500000)
            st.state = LinkState::Connecting;
        else
            st.state = last_conn_.load() ? LinkState::Streaming : LinkState::NoController;
        return st;
    }

private:
    struct Known {
        BridgeInfo info;
        double seen_s;
    };

    void set_error(const char *what, int code) {
        char b[160];
        snprintf(b, sizeof(b), "%s failed (Winsock error %d)", what, code);
        std::lock_guard<std::mutex> lock(m_);
        error_ = b;
        log_line(Log::Core, "ds4 bridge: %s", b);
    }

    void send_to(SOCKET s, const in_addr &ip, uint8_t *pkt, uint8_t type) {
        const int n = P::finish(pkt, type, ++tx_seq_, static_cast<uint64_t>(now_us()));
        sockaddr_in to{};
        to.sin_family = AF_INET;
        to.sin_port = htons(P::kControlPort);
        to.sin_addr = ip;
        sendto(s, reinterpret_cast<const char *>(pkt), n, 0, reinterpret_cast<const sockaddr *>(&to), sizeof(to));
    }

    void send_discover(SOCKET s) {
        uint8_t pkt[32] = {};
        P::wr<uint16_t>(pkt + 20, P::kDataPort);
        for (const in_addr &b : broadcast_targets())
            send_to(s, b, pkt, P::Discover);
    }

    void run() {
        WSADATA wsa{};
        if (WSAStartup(MAKEWORD(2, 2), &wsa) != 0) {
            set_error("WSAStartup", WSAGetLastError());
            return;
        }
        SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (s == INVALID_SOCKET) {
            set_error("socket", WSAGetLastError());
            WSACleanup();
            return;
        }
        BOOL yes = TRUE;
        setsockopt(s, SOL_SOCKET, SO_BROADCAST, reinterpret_cast<const char *>(&yes), sizeof(yes));
        DWORD timeout_ms = 20;
        setsockopt(s, SOL_SOCKET, SO_RCVTIMEO, reinterpret_cast<const char *>(&timeout_ms), sizeof(timeout_ms));
        sockaddr_in local{};
        local.sin_family = AF_INET;
        local.sin_port = htons(P::kDataPort);
        local.sin_addr.s_addr = INADDR_ANY;
        if (bind(s, reinterpret_cast<const sockaddr *>(&local), sizeof(local)) != 0) {
            set_error("bind UDP 47411", WSAGetLastError());
            closesocket(s);
            WSACleanup();
            return;
        }
        log_line(Log::Core, "ds4 bridge: UDP transport listening on 47411");

        std::array<uint8_t, 512> buf{};
        std::array<float, 1024> lat{}; // latency samples of the current second
        size_t lat_n = 0;
        std::array<int64_t, 10> rtts{}, offsets{};
        size_t ping_n = 0;
        int64_t offset_us = 0; // bridge clock - Vitox clock
        bool have_offset = false;
        int64_t next_sub = 0, next_ping = 0, next_discover = 0, second_start = now_us(), last_rx_from_sub = 0;
        uint32_t count_second = 0;
        uint32_t last_seq = 0;
        bool have_seq = false;
        uint64_t last_bridge_us = 0;
        in_addr sub{};
        bool have_sub = false;
        std::string auto_pick; // automatic mode: the bridge discovery chose

        while (!stop_) {
            const int64_t t = now_us();
            // ---- target changes (Settings) ----
            if (target_changed_.exchange(false)) {
                std::string target;
                {
                    std::lock_guard<std::mutex> lock(m_);
                    target = target_;
                }
                if (have_sub) {
                    uint8_t pkt[32] = {};
                    send_to(s, sub, pkt, P::Unsubscribe);
                }
                have_sub = parse_ip(target, sub);
                auto_pick.clear();
                have_seq = have_offset = false;
                ping_n = 0;
                last_rx_from_sub = t;
                next_sub = next_ping = next_discover = 0;
                std::lock_guard<std::mutex> lock(m_);
                sub_ip_ = have_sub ? target : std::string();
                last_state_us_ = 0;
                log_line(Log::Core, "ds4 bridge: target %s", target.empty() ? "automatic (discovery)" : target.c_str());
            }
            // ---- automatic mode: discover until a bridge answers; drop it again after 5 s of silence ----
            bool automatic;
            {
                std::lock_guard<std::mutex> lock(m_);
                automatic = target_.empty();
            }
            if (automatic && have_sub && t - last_rx_from_sub > 5000000) {
                log_line(Log::Core, "ds4 bridge: %s silent for 5 s, searching again", auto_pick.c_str());
                have_sub = false;
                auto_pick.clear();
                std::lock_guard<std::mutex> lock(m_);
                sub_ip_.clear();
            }
            if (discover_now_.exchange(false) || (automatic && !have_sub && t >= next_discover)) {
                send_discover(s);
                next_discover = t + 2000000;
            }
            // ---- lease + ping ----
            if (have_sub && t >= next_sub) {
                uint8_t pkt[32] = {};
                P::wr<uint16_t>(pkt + 20, P::kDataPort);
                P::wr<uint16_t>(pkt + 22, 0); // bridge default rate (500 Hz cap)
                pkt[24] = 0;                  // the bridge shows its own status on the lightbar
                send_to(s, sub, pkt, P::Subscribe);
                next_sub = t + 1000000;
            }
            if (have_sub && t >= next_ping) {
                uint8_t pkt[32] = {};
                P::wr<uint64_t>(pkt + 20, static_cast<uint64_t>(now_us()));
                send_to(s, sub, pkt, P::Ping);
                next_ping = t + 1000000;
            }
            // ---- per-second statistics ----
            if (t - second_start >= 1000000) {
                const float secs = (t - second_start) / 1e6f;
                float med = -1;
                if (lat_n) {
                    std::nth_element(lat.begin(), lat.begin() + lat_n / 2, lat.begin() + lat_n);
                    med = lat[lat_n / 2];
                }
                std::lock_guard<std::mutex> lock(m_);
                rate_hz_ = count_second / secs;
                latency_ms_ = med;
                count_second = 0;
                lat_n = 0;
                second_start = t;
            }

            sockaddr_in from{};
            int from_len = sizeof(from);
            const int n = recvfrom(s, reinterpret_cast<char *>(buf.data()), static_cast<int>(buf.size()), 0, reinterpret_cast<sockaddr *>(&from), &from_len);
            if (n <= 0) {
                // timeout, or ICMP port-unreachable reported as WSAECONNRESET; anything else (network down after a
                // suspend, ...) must not spin: wait a little and keep going
                const int e = n < 0 ? WSAGetLastError() : 0;
                if (n < 0 && e != WSAETIMEDOUT && e != WSAECONNRESET && e != WSAEMSGSIZE) {
                    if (++errors_ == 1 || errors_ % 500 == 0)
                        log_line(Log::Core, "ds4 bridge: recvfrom error %d (x%u)", e, errors_);
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                }
                continue;
            }
            const int64_t rx = now_us();
            P::Header h{};
            if (!P::check(buf.data(), n, h)) {
                ++dropped_;
                continue;
            }
            const bool from_sub = have_sub && from.sin_addr.s_addr == sub.s_addr;
            if (h.type == P::Announce) {
                BridgeInfo b;
                b.ip = ip_text(from);
                const char *name = reinterpret_cast<const char *>(buf.data() + 20);
                b.name.assign(name, strnlen(name, 32));
                b.fw[0] = buf[52], b.fw[1] = buf[53], b.fw[2] = buf[54];
                b.conn = buf[55];
                b.battery = buf[56];
                b.subscribed = buf[57];
                b.source = h.source;
                {
                    std::lock_guard<std::mutex> lock(m_);
                    auto it = std::find_if(bridges_.begin(), bridges_.end(), [&](const Known &k) { return k.info.ip == b.ip; });
                    if (it == bridges_.end()) {
                        bridges_.push_back({ b, rx / 1e6 });
                        log_line(Log::Core, "ds4 bridge: found '%s' at %s (source %s, fw %u.%u.%u, controller %s)", b.name.c_str(), b.ip.c_str(),
                            P::source_name(b.source), b.fw[0], b.fw[1], b.fw[2], b.conn ? "connected" : "none");
                    } else {
                        *it = { b, rx / 1e6 };
                    }
                }
                if (automatic && !have_sub) {
                    have_sub = parse_ip(b.ip, sub);
                    auto_pick = b.ip;
                    last_rx_from_sub = rx;
                    next_sub = next_ping = 0;
                    have_seq = have_offset = false;
                    ping_n = 0;
                    std::lock_guard<std::mutex> lock(m_);
                    sub_ip_ = b.ip;
                    log_line(Log::Core, "ds4 bridge: automatic mode subscribes to %s", b.ip.c_str());
                }
                continue;
            }
            if (!from_sub)
                continue;
            last_rx_from_sub = rx;
            if (h.type == P::Pong) {
                const int64_t t0 = static_cast<int64_t>(P::rd<uint64_t>(buf.data() + 20)), t1 = static_cast<int64_t>(P::rd<uint64_t>(buf.data() + 28));
                const int64_t t2 = static_cast<int64_t>(h.time_us), t3 = rx;
                const int64_t rtt = (t3 - t0) - (t2 - t1);
                if (rtt < 0 || rtt > 2000000)
                    continue;
                rtts[ping_n % rtts.size()] = rtt;
                offsets[ping_n % offsets.size()] = ((t1 - t0) + (t2 - t3)) / 2;
                ++ping_n;
                size_t best = 0;
                const size_t have = std::min(ping_n, rtts.size());
                for (size_t i = 1; i < have; ++i)
                    if (rtts[i] < rtts[best])
                        best = i;
                offset_us = offsets[best];
                have_offset = true;
                std::lock_guard<std::mutex> lock(m_);
                best_rtt_us_ = rtts[best];
                continue;
            }
            if (h.type != P::State)
                continue;
            // latest state wins: drop older / duplicate packets; resync after a bridge restart or a huge gap
            if (have_seq) {
                const int32_t d = static_cast<int32_t>(h.seq - last_seq);
                const bool restarted = d <= 0 && h.time_us < last_bridge_us;
                if (d <= 0 && !restarted)
                    continue;
                if (!restarted && d > 1 && d < 65536)
                    lost_ += static_cast<uint64_t>(d - 1);
            }
            have_seq = true;
            last_seq = h.seq;
            last_bridge_us = h.time_us;
            const P::StateBody b = P::parse_state(buf.data());
            Sample smp{};
            smp.buttons = b.buttons;
            smp.lx = b.lx, smp.ly = b.ly, smp.rx = b.rx, smp.ry = b.ry, smp.l2 = b.l2, smp.r2 = b.r2;
            for (int i = 0; i < 3; ++i)
                smp.gyro[i] = b.gyro[i], smp.accel[i] = b.accel[i];
            for (int i = 0; i < 2; ++i)
                smp.touch[i] = { b.touch[i].active, b.touch[i].id, b.touch[i].x, b.touch[i].y };
            smp.battery = b.battery, smp.power = b.power, smp.conn = b.conn, smp.caps = b.caps;
            smp.source = h.source;
            smp.flags = h.flags;
            smp.seq = h.seq;
            smp.bridge_us = h.time_us;
            smp.rx_us = rx;
            smp.latency_ms = have_offset ? (rx - (static_cast<int64_t>(h.time_us) - offset_us)) / 1000.0f : -1.0f;
            if (have_offset && lat_n < lat.size())
                lat[lat_n++] = smp.latency_ms;
            ++count_second;
            ++packets_;
            last_state_us_ = rx;
            last_conn_ = b.conn != 0;
            if (sink_)
                sink_->on_sample(smp);
        }
        if (have_sub) {
            uint8_t pkt[32] = {};
            send_to(s, sub, pkt, P::Unsubscribe);
        }
        closesocket(s);
        WSACleanup();
        log_line(Log::Core, "ds4 bridge: UDP transport stopped (%llu packets, %llu invalid, %llu lost)", static_cast<unsigned long long>(packets_.load()),
            static_cast<unsigned long long>(dropped_.load()), static_cast<unsigned long long>(lost_.load()));
    }

    Sink *sink_ = nullptr;
    std::thread thread_;
    std::atomic<bool> stop_{ false }, running_{ false }, target_changed_{ false }, discover_now_{ false };
    std::atomic<int64_t> last_state_us_{ 0 };
    std::atomic<bool> last_conn_{ false };
    std::atomic<uint64_t> packets_{ 0 }, dropped_{ 0 }, lost_{ 0 };
    uint32_t tx_seq_ = 0; // transport thread only
    uint32_t errors_ = 0; // transport thread only
    std::mutex m_;        // guards everything below
    std::string target_, sub_ip_, error_;
    std::vector<Known> bridges_;
    float rate_hz_ = 0, latency_ms_ = -1;
    int64_t best_rtt_us_ = -1;
};

} // namespace

Transport *udp_transport() {
    static UdpTransport t;
    return &t;
}

} // namespace vitox::ds4
#endif // VITOX_DS4
