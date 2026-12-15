# Security Policy

StickIn is loaded by the Windows sign-in screen (LogonUI) and stores a
password in the LSA. A flaw in it can lock people out of their PC or weaken
their sign-in, so please report problems privately.

## Supported versions

StickIn has no release yet. Until the first beta, only the newest code on
the default branch gets fixes. After that, only the newest release line is
supported.

## Reporting a vulnerability

Please do not open a public issue for a security problem.

Use GitHub's private vulnerability reporting: open the repository's
**Security** tab and choose **Report a vulnerability**
(<https://github.com/burakxrd/stickin/security/advisories/new>).

Include what you found, the Windows version and edition, the StickIn version
(file properties of `StickIn.dll`), whether the USB stick is FAT or NTFS,
and the steps to reproduce it. A trace from `C:\ProgramData\StickIn` and the
StickIn entries in the event log help, but remove anything you consider
private first. This is a one-person project, so please allow some time for
a fix.

## Scope

In scope: the credential provider (`StickIn.dll`), the `StickInKey` tool,
the setup and removal scripts in `setup/`, and the release packages.

Known limits are not vulnerabilities. For example, a stick left plugged in
unlocks the PC with one key press by design, like a key left in a car.
Open findings that still need testing on Windows are listed in `TODO.md`.

Out of scope: Windows itself, and the Microsoft sample code that StickIn is
derived from (see `THIRD-PARTY-NOTICES.txt`), unless StickIn's own changes
cause the problem.
