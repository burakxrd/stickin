# Changelog

## [0.1.1-beta] - 2026-12-25

Fixes a case where a slow USB key could unlock the PC by itself. Everyone on 0.1.0-beta should update: run the new
setup program over the old one, your keys keep working. Tried in a Windows 11 virtual machine, not yet on real PCs.

### Added

- Recovery command: if the sign-in screen does not open, `C:\Windows\stickin-off` in the recovery Command Prompt
  turns StickIn off. No registry commands to type.

### Fixed

- A USB drive that hangs or is very slow no longer blocks the sign-in screen. Until now PIN and password could not be
  opened while it hung. StickIn now waits at most 2 seconds, says that a drive is not responding, and carries on.

### Security

- A key stick that showed up in the first 20 seconds after locking or waking, but was so slow that it answered only
  later, signed in by itself with nobody at the PC. It now waits until the lock screen is lifted, however late it
  answers.

## [0.1.0-beta] - 2026-12-23

First public beta. Tried in Windows 10 22H2 and Windows 11 virtual machines only, not yet on real PCs.
The programs are not signed, so Windows shows an "unknown publisher" warning.

### Added

- Sign in to Windows with a USB stick: plug it in at the lock screen and you are signed in, or lift the lock
  screen with the stick plugged in.
- `StickInKey.exe` makes, tests and removes keys for local and password-protected Microsoft accounts, in
  English and Turkish. Numbered steps and colored results; plain text with `NO_COLOR` or an older console.
- Logo: a padlock whose keyhole is a USB port, on the programs, in setup and in the key tool.
- Automatic sign-in can be turned off: the USB key then waits for the arrow or Enter.
- Setup program (`StickIn-vX.Y.Z-x64-setup.exe`, English and Turkish): makes a restore point once per PC,
  installs and registers the sign-in option, and appears in the list of installed apps. Uninstalling removes
  every stored password. The zip package does the same with `Install.cmd` and `Uninstall.cmd`.
- Own Windows event log ("StickIn") for sign-ins, blocks, copies and key changes.
- Optional trace log for troubleshooting (`HKLM\SOFTWARE\StickIn\Trace`).

### Security

- The stick holds no password, only a random key file. The password is stored in LSA private data,
  encrypted with AES-256-GCM under a key bound to the stick's hardware serial number and the user's SID.
- A copied key file on another stick does not work.
- A wrong stored password is tried once, then the key is turned off (no account lockout).
- A stick that is already plugged in after start-up or sleep waits until you lift the lock screen.
- The installer refuses a package folder that other accounts can change.
- On NTFS sticks the key file can only be read by SYSTEM and administrators.
- Release binaries are built with ASLR, DEP, Control Flow Guard and CET shadow stack compatibility.

### Known limits

See "Threat model" in `README.md` and the open items in `TODO.md`.
