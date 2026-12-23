---
order: 1
icon: ic:round-rocket-launch
---

# Startup

Automatically starts the emulator, launches the client, and enters the game.

Automatic emulator startup requires additional configuration in the startup settings and enabling `Retry launching the emulator when ADB connection fails` in the connection settings.

If the game is showing the disconnection popup, Startup taps confirm to reconnect and then continues into the game.

## Account Switch

Enable this feature and fill in the account in `Settings - Advanced settings - Account Switch`. It needs to be used together with configuration switching or scheduled execution. An account switch operation will be performed each time the `Startup` task is executed.

Only supports switching to already logged-in accounts, using the login name for identification. Please ensure that the input content is unique among all logged-in accounts.

- Examples:
  - Official server: `123****8901` can be entered as `123****8901`, `123`, `8901`, or `3****8`
  - Bilibili server: `Zhang San` can be entered as `Zhang San`, `Zhang`, or `San`
  - Traditional Chinese server: Email-based, e.g. `ab****01@gmail.com`. Entering the plain-text portion without asterisks is recommended, e.g. `01@gmail`
  - YostarKR server: Email-based, e.g. `ab****01@gmail.com`. Entering the plain-text portion without asterisks is recommended, e.g. `01@gmail`

## Connection Settings

[Click here](../connection.md)
