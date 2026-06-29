#!/usr/bin/env bash
# Build 64-bit AI Quota Monitor plugin for TrafficMonitor 1.86 (x64)
# Requires: MSYS2 mingw64 toolchain at C:\msys64\mingw64\bin
export PATH=/mingw64/bin:$PATH
echo "Toolchain: $(which g++)  target: $(g++ -dumpmachine)"
cd "d:/pythonProject/trafficmonitor-plugins/QuotaMonitorPlugin" || exit 1
rm -f QuotaMonitorPlugin_x64.dll

SRC="dllmain.cpp QuotaMonitorPlugin.cpp QuotaSlotItem.cpp
     ClaudeQuotaProvider.cpp OpenAICodexQuotaProvider.cpp DeepSeekBalanceProvider.cpp
     ApiKeyBalanceProvider.cpp ProviderIcons.cpp
     SecureConfigStore.cpp RefreshScheduler.cpp SlotConfigDialog.cpp
     HttpHelper.cpp JsonParser.cpp pch.cpp"

windres ProviderIcons.rc -O coff -o ProviderIcons.res

g++ -std=c++17 -shared -o QuotaMonitorPlugin_x64.dll \
    $SRC ProviderIcons.res \
    -fno-exceptions -fno-rtti \
    -static -static-libgcc -static-libstdc++ \
    -Wl,--gc-sections -O2 \
    -lwinhttp -lwininet -lgdiplus -lole32 -lgdi32 -luser32 -lcrypt32 -lcomctl32 2>&1

ret=$?
echo "BUILD_EXIT: $ret"
if [ $ret -eq 0 ]; then
    echo "--- File type: ---"
    file QuotaMonitorPlugin_x64.dll
    echo "--- Dependencies (expect system DLLs only): ---"
    objdump -p QuotaMonitorPlugin_x64.dll | grep "DLL Name:"
    echo "--- Export: ---"
    objdump -p QuotaMonitorPlugin_x64.dll | grep -i tmplugin
    strip QuotaMonitorPlugin_x64.dll
    echo "--- Stripped: ---"
    ls -la QuotaMonitorPlugin_x64.dll
fi
