# ds4bridge.py: DS4 bridge protocol test tool

Single file, Python 3.8 or newer, standard library only (nothing to `pip install`).
Spec: [docs/ds4-bridge-protocol.md](../../docs/ds4-bridge-protocol.md).

| Command | What it does |
|---|---|
| `python ds4bridge.py fake` | Pretends to be a bridge with a moving synthetic controller (sticks circle, one button at a time, gyro sway, a finger sweeping the touchpad). Vitox finds it like a real bridge. |
| `python ds4bridge.py listen` | Pretends to be Vitox: discovers bridges, subscribes to the first one, prints live state, measures rate and latency. |
| `python ds4bridge.py listen --check --seconds 30` | Same, then prints PASS/FAIL protocol checks (sizes, CRC, ranges, 500 Hz cap, 100 ms keep-alive, sequence). |
| `python ds4bridge.py listen --bridge 192.168.1.50` | Skip discovery, use this IP. |
| `python ds4bridge.py listen --csv pi.csv` | Also write one CSV row per packet (to compare two bridges). |
| `python ds4bridge.py fake --no-controller` | A bridge with no DS4 connected (1 Hz heartbeats, `conn` = 0). |
| `python ds4bridge.py selftest` | Checks the tool itself over loopback. |

Ports: the bridge side listens on UDP 47410, the Vitox side on UDP 47411. Only one program per PC can use
each port, so don't run `listen` while another `listen` is running.

## Windows firewall

The first time you run `fake` or `listen`, Windows may show **"Windows Security: Windows Defender Firewall has
blocked some features of this app"** for Python. Tick **Private networks** and click **Allow access**.
If you missed the prompt: Start > "Allow an app through Windows Firewall" > Change settings > find
"Python" > tick Private > OK.

`fake` must be allowed or the Xbox cannot reach it. `listen` must be allowed or bridge packets never arrive.
