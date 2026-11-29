# Security

Clipboard Saver 1.2.1 is the version covered by this policy. It reads clipboard data through Windows APIs. Clipboard content, exports, settings and technical logs are local. Windows has its own clipboard history and synchronization settings.

## Report a vulnerability

Contact the project owner privately through the channel where you received the build. The project has yet to establish a public security contact. Include the app version, Windows version and reproduction steps using synthetic data. Remove personal paths, clipboard contents, exported files and credentials before attaching diagnostics.

## Release checks

The update channel is configured at build time and opened by a user action. The app validates the GitHub origin, release version, expected package name, size, format and SHA-256. Installer downloads carrying an Authenticode signature must pass Windows trust verification and match the build's configured signer. A build with a pinned signer rejects unsigned installers. This build uses unsigned packages and does not execute downloaded files. Windows retains its normal download security checks. SHA-256 supplied through the release channel detects corruption and is not independent publisher authentication. [Update design and verification](docs/UPDATES.md)


## Paste target

A paste request is tied to the original foreground window and focused control. Clipboard Saver rechecks both and the clipboard sequence before asking Windows to insert Ctrl+V. Windows integrity and foreground restrictions remain in force. Logs do not include clipboard data or target window titles.
