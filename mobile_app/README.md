# GTMT Scanner

Android app (Flutter) that scans the sensor boards' BLE advertisements, checks and decrypts them, and plots the readings.

```
cp lib/gtmt_keys.example.dart lib/gtmt_keys.dart   # then put your own GTMT_KEY_L1 in it
flutter pub get
flutter test
flutter build apk --release --target-platform android-arm64
```
