set(QG_AUDIO_SRCS "qg_audio.cpp" "voice/XiaozhiClient.cpp" "voice/XiaozhiActivationClient.cpp")
set(QG_AUDIO_REQUIRES esp_codec_dev esp_audio_codec esp_audio_effects esp_driver_i2s
    esp_xiaozhi mcp-c-sdk esp_http_client esp_event app_update esp_hw_support efuse
    json mbedtls esp_app_format)
