<p align="center">
  <img src="assets/stickin.svg" alt="StickIn logo: a padlock whose keyhole is a USB port" width="120">
</p>

<h1 align="center">StickIn</h1>

<p align="center"><strong>Sign in to Windows with a USB stick.</strong></p>

<p align="center">
  <a href="https://github.com/burakxrd/stickin/releases"><img src="https://img.shields.io/github/v/release/burakxrd/stickin?include_prereleases&label=release&color=D99A00" alt="Latest release"></a>
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011%20x64-555" alt="Windows 10 | 11 x64">
  <a href="LICENSE"><img src="https://img.shields.io/badge/license-MIT-555" alt="MIT"></a>
</p>

<p align="center">English | <a href="README.tr.md">Türkçe</a></p>

---

Plug in your stick at the lock screen and Windows opens, with no typing. Any ordinary USB stick works, as long as it
reports a serial number. Your password and PIN keep working as before.

<p align="center"><strong><a href="https://github.com/burakxrd/stickin/releases">Download for Windows</a></strong></p>

<p align="center">
  <img src="docs/media/unlock.gif" alt="A laptop at the Windows sign-in screen says no USB key was found; a USB stick slides into its port and the desktop opens" width="880">
</p>

<details>
<summary><strong>More: making a key</strong></summary>

<p align="center">
  <img src="docs/media/make-key.gif" alt="The StickIn key tool: choose the stick, the Windows account and type the password; the tool says DONE" width="880">
</p>

</details>

> **Beta, use at your own risk.** StickIn runs inside the Windows sign-in screen, and so far it has been tried only in
> Windows 10 and 11 virtual machines. Know your password before you install, and read
> [Recovery](#recovery-if-the-sign-in-screen-does-not-open).

## Install

1. Download `StickIn-vX.Y.Z-x64-setup.exe` from [Releases](https://github.com/burakxrd/stickin/releases) and run it.
   The setup makes a restore point the first time.
2. On the last page, plug in your stick and leave **Make a USB key now** ticked.
3. Choose the stick and your account, then type your password (not your PIN). Lock the PC with Win+L and try it.

**"Windows protected your PC"?** The programs are not signed yet. Choose **More info → Run anyway**. On PCs with Smart App
Control turned on, Windows blocks unsigned programs with no exception, so StickIn does not work there.

To check a download, compare it with `SHA256SUMS.txt` (`Get-FileHash StickIn-*.exe` in PowerShell).

**Later:** Start menu → **StickIn key tool**.

| Option | What it does |
|---|---|
| `1` | Makes a new key, or replaces one (for example after you change your password). |
| `2` | Turns off the USB key for a user. Do this if you lose the stick. |
| `3` | Turns automatic sign-in off or on. When off, the stick still opens Windows, but only after you press Enter. |
| `4` | Language: Turkish, English or the same as Windows. |

**Update:** run the newer setup; your keys keep working. **Uninstall:** Settings → Apps → Installed apps → StickIn. It also
deletes the stored passwords.

<details>
<summary>Without the setup program (zip)</summary>

`StickIn-vX.Y.Z-x64.zip` holds the same files. Right-click it → **Properties** → **Unblock**, extract it in your Downloads
folder and double-click `Install.cmd`. It stops if other accounts on the PC could change the files in that folder.
`Uninstall.cmd` removes StickIn.

</details>

## How it works

- **The stick holds no password**, only a random key file (`winlogin.key`).
- **Your password stays on the PC**, encrypted (AES-256-GCM), where only Windows and administrators can read it. It opens
  only with the key file on that exact stick.
- **A copy of the key file on another stick does not work:** the key is tied to the stick's hardware serial number.
- **No lockouts:** if Windows rejects the stored password, StickIn tries once and turns that key off.

| When | What happens |
|---|---|
| The stick is in when the PC starts or locks | Lift the lock screen and you are signed in. |
| You plug it in at the lock screen | You are signed in at once. |
| It reappears after sleep, or in the first 20 seconds after start-up | It waits until you lift the lock screen. |
| No stick, a copy, an old key or someone else's stick | The screen says why. Use your password or PIN. |

## What it does not protect against

- **The stick is the key.** Anyone who has it can sign in to this PC as you. Treat it like a house key, and do not leave it
  plugged in when you walk away.
- **The PC and the stick together.** An administrator who has the stick, or a thief with an unencrypted disk and the
  stick, can get the password out. BitLocker is recommended.
- **A Microsoft account password works online too**, not only on this PC. After you change it online, this PC accepts the
  old one until you sign in once with the new one, so remove a lost key with the tool.
- **Remote control tools** (TeamViewer, AnyDesk, VNC, Quick Assist) look like the person at the PC. Remote Desktop does not
  offer the USB key.
- **A special device that fakes the serial number** can use a copied key file. The serial number is not secret.

## Known limits

- Local accounts and Microsoft accounts with a password only. No domain, work or school accounts.
- Not tried yet: sleep and Modern Standby on real PCs, several stick models, USB hubs, card readers, USB-C adapters. After
  Modern Standby, a stick that is still plugged in may sign in by itself.
- If Windows mounts a stick more than 20 seconds after the sign-in screen appears, it counts as freshly plugged in.
- A faulty USB device can freeze the sign-in screen for a few seconds.
- Some cheap sticks share a serial number. In a card reader, the serial can be the reader's; the tool warns you.

## Recovery (if the sign-in screen does not open)

StickIn does not hide the password option, so normally you can always use your password. If the sign-in screen itself
crashes:

1. Open the recovery environment: hold Shift and choose **Restart** on the sign-in screen. If that screen never appears, cut
   the start-up twice in a row (hold the power button when the Windows logo shows). If no menu comes up, start from a Windows
   installation USB and choose **Repair your computer**.
2. **Troubleshoot → Advanced options → System Restore**, and pick "Before installing StickIn".
3. If that does not help, open **Command Prompt** there and type:

   ```bat
   reg load HKLM\OFF C:\Windows\System32\config\SOFTWARE
   reg delete "HKLM\OFF\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}" /f
   reg unload HKLM\OFF
   wpeutil reboot
   ```

   The Windows drive may have another letter there; check with `dir D:\Windows`. With BitLocker, Windows asks for the
   recovery key first.

## Code signing policy

Releases are not signed yet; the project will apply for free code signing by the [SignPath Foundation](https://signpath.org).
Until then, `gh attestation verify StickIn-vX.Y.Z-x64-setup.exe -R burakxrd/stickin` confirms that this repository's CI built
the file.

- Author, reviewer and approver of releases: [burakxrd](https://github.com/burakxrd).
- Release files are built only by [GitHub Actions](.github/workflows/build.yml) from a version tag.
- Privacy: this program will not transfer any information to other networked systems.

## More

- Security problem? Please report it privately: [SECURITY.md](SECURITY.md).
- [Changelog](CHANGELOG.md). In Turkish: [technical details](docs/TEKNIK.md), [tests](docs/VM_TEST.md), [plans](TODO.md).
- MIT license ([LICENSE](LICENSE)). Parts come from Microsoft's MIT-licensed `SampleV2CredentialProvider`
  ([notices](THIRD-PARTY-NOTICES.txt)).

Built with Claude Code; design, threat model and review by me.
