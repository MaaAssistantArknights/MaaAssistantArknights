# ARPS Device Binary

`arps-device.apk` is the device-side ARPS screenshot backend binary pushed to `/data/local/tmp/arps-device.apk` and executed via `app_process` (not installed as an Android app).

- Upstream repository: [VisoTC/ARPS](https://github.com/VisoTC/ARPS)
- Release tag: [`v0.1.2`](https://github.com/VisoTC/ARPS/releases/tag/v0.1.2)
- Commit: `a9174d504ec9c8451405410251ae949fac50ef02`
- SHA-256: `ddd2f766ed48165d9ec660b2fb57465abb4204534f4d06051c68aa1b7ea16acd`
- License: MIT (see [LICENSE](./LICENSE))

## Build From Source

```bash
./gradlew --no-daemon :device:assembleRelease
```

## Verify Release Provenance

```bash
gh attestation verify resource/arps/arps-device.apk -R VisoTC/ARPS
```
