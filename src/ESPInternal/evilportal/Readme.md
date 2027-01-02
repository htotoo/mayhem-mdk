# WIFI Evil Portal (standalone app for ESP32PP)

PortaPack standalone app (Utilities menu) that controls the ESP32PP
on-system Evil Portal / captive portal over I2C. Start/stop the portal,
pick a login template (Free WiFi / Google / Microsoft) and watch the live
captured-credential count. For authorized security-awareness / pentest use.

# Build

```sh
./mbt evilportal
```

Output: `src/output_ppmp/evilportal.ppmp` and `src/output_h/evilportal.h`.
Copy `src/output_h/evilportal.h` into ESP32-Portapack/Source/extapps/ and register
it with `PPHandler::add_app` to include it as an ext-app.
