The XiaozhiClient and XiaozhiActivationClient adapters are from Waveshare's
[ESP32-C5-Touch-LCD-3.5 factory example](https://github.com/waveshareteam/ESP32-C5-Touch-LCD-3.5/tree/a39067a9b897f54c2b8dccb597542caa4e826349/examples/factory)
at revision a39067a9b897f54c2b8dccb597542caa4e826349, copyright 2026 Waveshare,
Apache-2.0. This port omits the developer tools. The board identity
uses the same default NVS partition as esp_xiaozhi.

The original factory example for this board displays the activation code on
screen. It ships without the optional SPIFFS prompt recordings. This port
also uses on-screen activation and the official tap-to-talk path.
