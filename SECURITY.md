# Security policy / Güvenlik politikası

StickIn runs inside the Windows sign-in screen (LogonUI) as SYSTEM and stores
passwords, so security reports are welcome.

## Reporting a vulnerability

Please report privately through GitHub: the repository's **Security** tab →
**Report a vulnerability**. Do not open a public issue or pull request for a
vulnerability.

Include the StickIn version (file version of `StickIn.dll` / `StickInKey.exe`),
the Windows version, and steps to reproduce.

## Supported versions

Only the latest release gets security fixes.

## Scope

In scope: the credential provider (`StickIn.dll`), the key tool
(`StickInKey.exe`) and the setup scripts in `setup/`. What StickIn does and does
not protect against is described in the README, section "Tehdit modeli"
(threat model). Issues listed there as not protected (for example someone with
both the PC and the stick on an unencrypted disk, or malware running as
administrator) are known limits, not vulnerabilities.

---

## Türkçe

Güvenlik açıklarını lütfen herkese açık issue yerine GitHub üzerinden gizli
bildirin: depo → **Security** sekmesi → **Report a vulnerability**. StickIn
sürümünü, Windows sürümünü ve adımları yazın. Sadece son sürüm güvenlik düzeltmesi alır. Neyin korunduğu ve neyin
korunmadığı README'deki "Tehdit modeli" bölümündedir; orada "korumaz" diye
yazılanlar bilinen sınırlardır.
