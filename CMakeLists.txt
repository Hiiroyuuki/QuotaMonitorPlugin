cmake_minimum_required(VERSION 3.15)
project(QuotaMonitorPlugin VERSION 1.0.0 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(QuotaMonitorPlugin SHARED
    pch.h pch.cpp framework.h
    dllmain.cpp
    QuotaMonitorPlugin.h QuotaMonitorPlugin.cpp
    QuotaSlotItem.h QuotaSlotItem.cpp
    IQuotaProvider.h QuotaTypes.h
    ClaudeQuotaProvider.h ClaudeQuotaProvider.cpp
    OpenAICodexQuotaProvider.h OpenAICodexQuotaProvider.cpp
    DeepSeekBalanceProvider.h DeepSeekBalanceProvider.cpp
    ApiKeyBalanceProvider.h ApiKeyBalanceProvider.cpp
    ProviderIcons.h ProviderIcons.cpp resource.h ProviderIcons.rc
    SecureConfigStore.h SecureConfigStore.cpp
    RefreshScheduler.h RefreshScheduler.cpp
    SlotConfigDialog.h SlotConfigDialog.cpp
    HttpHelper.h HttpHelper.cpp
    JsonParser.h JsonParser.cpp
)

target_include_directories(QuotaMonitorPlugin PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})

set_property(TARGET QuotaMonitorPlugin PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

target_link_libraries(QuotaMonitorPlugin PRIVATE
    winhttp wininet gdiplus ole32 gdi32 user32 crypt32 comctl32
)

target_precompile_headers(QuotaMonitorPlugin PRIVATE pch.h)

set_target_properties(QuotaMonitorPlugin PROPERTIES
    RUNTIME_OUTPUT_DIRECTORY "${CMAKE_SOURCE_DIR}"
)
