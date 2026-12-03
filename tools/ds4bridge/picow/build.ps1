# Builds vitox_ds4_picow.uf2 for the Raspberry Pi Pico W.
# Needs: Arm GNU toolchain, Pico SDK 2.x, picotool + pioasm (prebuilt from raspberrypi/pico-sdk-tools), CMake, Ninja.
#   .\build.ps1                       # development build (a wifi_secrets.cmake network is built in, if present)
#   .\build.ps1 -Release              # firmware to share: never a built-in network (build-release\)
#   .\build.ps1 -Pico D:\pico          # other tools folder
param(
    [string]$Pico = "C:\Vitox\tools\pico",
    [string]$Build = "",
    [switch]$Release
)
$ErrorActionPreference = "Stop"
if (-not $Build) { $Build = if ($Release) { "$PSScriptRoot\build-release" } else { "$PSScriptRoot\build" } }
$env:PICO_SDK_PATH = "$Pico\pico-sdk"
$env:PICO_TOOLCHAIN_PATH = "$Pico\arm"
cmake -S $PSScriptRoot -B $Build -G Ninja -DCMAKE_BUILD_TYPE=Release "-DVITOX_RELEASE=$(if ($Release) { 'ON' } else { 'OFF' })" `
    "-Dpicotool_DIR=$Pico\picotool\picotool" "-Dpioasm_DIR=$Pico\sdk-tools\pioasm"
if ($LASTEXITCODE) { throw "cmake configure failed" }
cmake --build $Build
if ($LASTEXITCODE) { throw "build failed" }
Get-Item "$Build\vitox_ds4_picow.uf2"
