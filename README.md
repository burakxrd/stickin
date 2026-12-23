<img src="assets/stickin.svg" alt="" width="96">

# StickIn

English | [Türkçe](README.tr.md)

StickIn signs you in to Windows with a USB stick. Plug in your stick at the lock screen and Windows
opens, with no typing. It is a sign-in option (a credential provider) for the Windows sign-in screen,
plus a small tool, `StickInKey.exe`, that makes the key.

> **Beta, use at your own risk.** StickIn runs inside the Windows sign-in screen. It has been tested in
> Windows 10 and Windows 11 virtual machines, not yet on many real PCs. Your normal password and PIN
> always keep working, and the recovery steps below remove StickIn if the sign-in screen breaks. Make a
> restore point (the installer does) and know your password before you install.

## What it does

- The USB stick holds no password. It holds a random key file (`winlogin.key`) for one Windows user.
- Your password is stored on the PC, encrypted, where only Windows itself and administrators can read
  it. Only the key file on that exact stick can unlock it.
- A copy of the key file on another stick does not work: the key is tied to the stick's hardware serial
  number.
- If Windows rejects the stored password (for example, you changed your password), StickIn tries once,
  then turns that key off. Your account is not locked out by repeated tries.

| When | What happens |
|---|---|
| The stick is plugged in when the PC starts or locks | The lock screen shows. Press a key, click or swipe it away, and you are signed in. |
| You plug in the stick while the lock screen is on | You are signed in at once. |
| The stick reappears after sleep, or in the first 20 seconds after start-up | It waits until you lift the lock screen. |
| No stick | The tile says no USB key was found. Use your password or PIN. |
| A copy, an old key or someone else's stick | The tile says why, and nothing is tried. |

To make StickIn wait for you, turn automatic sign-in off: Start menu → **StickIn key tool** → `3` (or
`StickInKey.exe --auto-sign-in off` as administrator). The stick then still signs you in without a password,
but only after you press the arrow or Enter on the sign-in screen. The setting covers every user of the PC.

## Threat model

> **What StickIn protects against**
> - Someone who finds or copies the key file: it holds no password, and a copy on another stick does not work.
> - Programs and standard users on the PC: they cannot read the stored password.
> - Lockouts: a wrong stored password is sent once, then the key is turned off.
>
> **What StickIn does not protect against**
> - **The stick is the key.** Anyone who has your stick can sign in to this PC as you. Treat it like a
>   house key. If you lose it, remove the key with `StickInKey.exe`.
> - **A stick left plugged in signs in with one key press.** This is by design: whoever reaches the lock
>   screen while the stick is in the PC is signed in when they lift it. Take the stick with you.
> - Someone with administrator rights on the PC who also has the stick can get the password out. Without
>   BitLocker, someone who has both the PC's disk and the stick can too. BitLocker is recommended.
> - Remote control tools (TeamViewer, AnyDesk, VNC, Quick Assist) look like the person at the PC. While the
>   stick is plugged in, someone connected with them can sign in with one click.
> - With a Microsoft account, the stored password is your online password. It works on the web, not only
>   on this PC.

## Install

1. Download `StickIn-vX.Y.Z-x64-setup.exe` from [Releases](https://github.com/burakxrd/stickin/releases) and
   check it against `SHA256SUMS.txt` (`Get-FileHash StickIn-*.exe` in PowerShell). Releases are not code-signed
   yet, so Windows may show "Windows protected your PC". Choose **More info → Run anyway**, or before you open
   the file, right-click it → **Properties** → tick **Unblock** → **OK**.
2. Run it. Windows asks for administrator permission. The setup makes a restore point (once per PC), copies
   `StickIn.dll` to `System32` and registers it.
3. On the last page, plug in your USB stick and leave **Make a USB key now** ticked. `StickInKey.exe` opens:
   choose the stick, the user and type that user's password. The tool checks the password with Windows and
   tests the new key at the end.

If you did not make a key during setup, or need a new one: Start menu → **StickIn key tool** → `1`.

To update, run the newer setup. Your keys keep working.

Without the setup program: `StickIn-vX.Y.Z-x64.zip` holds the same files. Unblock the zip as above, extract it
in your Downloads folder and double-click `Install.cmd`. It stops if other accounts on the PC could change the
files in that folder.

## Uninstall

Windows **Settings → Apps → Installed apps → StickIn → Uninstall** (with the zip package: `Uninstall.cmd`). It removes the stored passwords of all users, the sign-in option, the block list,
the StickIn event log and the DLL. The `winlogin.key` file on the stick then does nothing and can be deleted.

To turn off the USB key for one user only: `StickInKey.exe` → `[2]`.

## Recovery (if the sign-in screen does not open)

StickIn does not hide the password option, so normally you can always sign in with your password. If the
sign-in screen itself crashes:

1. Open the recovery environment. If the sign-in screen appears, hold Shift and choose **Restart**. If it never
   does, cut the start-up twice in a row (hold the power button when the Windows logo shows); the third start runs
   diagnostics and offers **Advanced options**. Newer Windows 11 versions may start normally without showing the
   menu; then start from a Windows installation or recovery USB made on another PC and choose **Repair your computer**.
2. Troubleshoot → Advanced options. Easiest is **System Restore**: pick the point "Before installing StickIn".
   If there is none or it does not help, open **Command Prompt**.
3. `reg load HKLM\OFF C:\Windows\System32\config\SOFTWARE`
4. `reg delete "HKLM\OFF\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}" /f`
5. `reg unload HKLM\OFF`, then `wpeutil reboot`.

In the recovery environment the Windows drive may have a letter other than `C:`. Check with `dir D:\Windows`.

## Known limits

- Works with local accounts and local accounts linked to a Microsoft account. Domain and work or school
  (Entra ID) accounts are not supported. Microsoft accounts without a password cannot use it.
- Microsoft account: after you change the password online, this PC still accepts the old password (also
  from the stick) until you sign in once with the new one. To cancel a lost key, remove it with the tool;
  changing the password is not enough.
- The stick must report a hardware serial number. The serial is not secret, some cheap sticks share the
  same serial, and in a card reader it is the reader's serial, not the card's.
- The tool warns before it puts a key on a removable drive that is not on USB (such as a built-in card reader).
- Tested only in virtual machines: hibernate and fast startup. Not tested yet: sleep and Modern Standby, several different
  sticks, USB hubs, card readers and USB-C adapters.
- On PCs with Modern Standby, waking up may not be noticed as a wake, so a stick that reappears then may
  count as freshly plugged in and sign in at once.
- At start-up, a stick that Windows mounts more than 20 seconds after the sign-in screen appears counts
  as freshly plugged in.
- Reading the stick happens on the sign-in screen's main thread. A USB device that hangs can freeze the
  sign-in screen for a few seconds at each lock.
- Releases are not code-signed yet. With Smart App Control turned on (Windows Security → App & browser
  control), Windows blocks unsigned files and offers no per-app exception, so StickIn does not work there.
  Signing in with your password is not affected. See [docs/SIGNING.md](docs/SIGNING.md).

More detail (in Turkish): [README.tr.md](README.tr.md). Planned work: [TODO.md](TODO.md).

## Code signing policy

Releases are not signed yet. After the first release the project will apply for free code signing by the
[SignPath Foundation](https://signpath.org). Until then, check a download with `SHA256SUMS.txt`, or confirm that
this repository's CI built it: `gh attestation verify StickIn-vX.Y.Z-x64-setup.exe -R burakxrd/stickin`.

- Author, reviewer and approver of releases: [burakxrd](https://github.com/burakxrd).
- Release files are built only by [GitHub Actions](.github/workflows/build.yml) from a version tag.
- Privacy: this program will not transfer any information to other networked systems.

## Reporting a security problem

Please do not open a public issue. Use the repository's **Security** tab → **Report a vulnerability**.
What to include and what is in scope: [SECURITY.md](SECURITY.md).

## License

MIT ([LICENSE](LICENSE)). Parts derived from Microsoft's MIT-licensed `SampleV2CredentialProvider` sample:
[THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

Built with Claude Code; design, threat model and review by me.
