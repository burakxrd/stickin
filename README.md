# StickIn

English | [Türkçe](README.tr.md)

StickIn signs you in to Windows with a USB stick. Plug in your stick at the lock screen and Windows
opens, with no typing. It is a sign-in option (a credential provider) for the Windows sign-in screen,
plus a small tool, `StickInKey.exe`, that makes the key. In the Turkish interface it is called **Takgir**.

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

1. Download `StickIn-vX.Y.Z-x64.zip` from [Releases](https://github.com/burakxrd/stickin/releases) and check it
   against `SHA256SUMS.txt` (`Get-FileHash StickIn-*.zip` in PowerShell). Releases are not code-signed yet, so
   before you extract it, right-click the zip → **Properties** → tick **Unblock** → **OK**. Then Windows does not
   show its "Windows protected your PC" warning for the files inside. If you skip this and the warning appears,
   choose **More info → Run anyway**. Extract it in your Downloads folder.
   The installer stops if other accounts on the PC could change the files in that folder.
2. Plug in your USB stick and double-click `Install.cmd`. Windows asks for administrator permission.
3. The installer makes a restore point (once per PC), copies `StickIn.dll` to `System32` and registers it.
4. It then offers to open `StickInKey.exe`: choose the stick, the user and type that user's password.
   The tool checks the password with Windows and tests the new key at the end.

To update, run `Install.cmd` from the newer package. Your keys keep working.

## Uninstall

Run `Uninstall.cmd`. It removes the stored passwords of all users, the sign-in option, the block list,
the StickIn event log and the DLL. The `winlogin.key` file on the stick then does nothing and can be deleted.

To turn off the USB key for one user only: `StickInKey.exe` → `[2]`.

## Recovery (if the sign-in screen does not open)

StickIn does not hide the password option, so normally you can always sign in with your password. If the
sign-in screen itself crashes:

1. On the sign-in screen, hold Shift and choose **Restart** → Troubleshoot → Advanced options → Command Prompt.
2. `reg load HKLM\OFF C:\Windows\System32\config\SOFTWARE`
3. `reg delete "HKLM\OFF\Microsoft\Windows\CurrentVersion\Authentication\Credential Providers\{22bcb6c7-daab-4fe6-a531-7ad9dc340d0d}" /f`
4. `reg unload HKLM\OFF`, then restart.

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
- Not tested yet on real hardware: sleep, hibernate, fast startup and Modern Standby, several different
  sticks, USB hubs, card readers and USB-C adapters.
- On PCs with Modern Standby, waking up may not be noticed as a wake, so a stick that reappears then may
  count as freshly plugged in and sign in at once.
- At start-up, a stick that Windows mounts more than 20 seconds after the sign-in screen appears counts
  as freshly plugged in.
- Reading the stick happens on the sign-in screen's main thread. A USB device that hangs can freeze the
  sign-in screen for a few seconds at each lock.
- The check for "the user lifted the lock screen" may count the key release of Win+L as user input.
- Releases are not code-signed yet. With Smart App Control turned on (Windows Security → App & browser
  control), Windows blocks unsigned files and offers no per-app exception, so StickIn does not work there.
  Signing in with your password is not affected. See [docs/SIGNING.md](docs/SIGNING.md).

More detail (in Turkish): [README.tr.md](README.tr.md). Planned work: [TODO.md](TODO.md).

## Reporting a security problem

Please do not open a public issue. Use the repository's **Security** tab → **Report a vulnerability**.
What to include and what is in scope: [SECURITY.md](SECURITY.md).

## License

MIT ([LICENSE](LICENSE)). Parts derived from Microsoft's MIT-licensed `SampleV2CredentialProvider` sample:
[THIRD-PARTY-NOTICES.txt](THIRD-PARTY-NOTICES.txt).

Built with Claude Code; design, threat model and review by me.
