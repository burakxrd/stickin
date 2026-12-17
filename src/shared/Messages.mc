; // StickIn event messages, compiled into StickIn.dll by mc.exe (see the
; // CustomBuild step in StickIn.vcxproj and StickInKey.vcxproj).
; //
; // Events go to their own classic log "StickIn" (Applications and Services
; // Logs), registered by setup/install.ps1. Event Viewer shows the text in its
; // own UI language. Insertion strings only ever hold Windows user names and
; // NTSTATUS codes: never passwords, tokens, record ids, stick serials or any
; // text read from a USB stick.
; //
; // This file is UTF-8 with a BOM, which mc.exe needs to read the Turkish text.

MessageIdTypedef=DWORD

SeverityNames=(Success=0x0:STICKIN_SEVERITY_SUCCESS
               Informational=0x1:STICKIN_SEVERITY_INFORMATIONAL
               Warning=0x2:STICKIN_SEVERITY_WARNING
               Error=0x3:STICKIN_SEVERITY_ERROR
              )

LanguageNames=(English=0x409:MSG00409
               Turkish=0x41F:MSG0041F
              )

; // ---- Sign-in screen (StickIn.dll inside LogonUI) ----

MessageId=100
Severity=Informational
SymbolicName=MSG_KEY_LOGON
Language=English
%1 signed in with the USB key.
.
Language=Turkish
%1 USB anahtarla oturum açtı.
.

MessageId=101
Severity=Error
SymbolicName=MSG_KEY_BLOCKED
Language=English
Windows rejected the password stored for %1 (the password may have changed). The USB key of this user is turned off so the account is not locked out. Create the key again with StickInKey.exe.
.
Language=Turkish
Windows, %1 için saklanan parolayı reddetti (parola değişmiş olabilir). Hesabın kilitlenmemesi için bu kullanıcının USB anahtarı devre dışı bırakıldı. Anahtarı StickInKey.exe ile yeniden oluşturun.
.

MessageId=102
Severity=Warning
SymbolicName=MSG_KEY_LOGON_FAILED
Language=English
Signing in %1 with the USB key failed (status %2). Windows' own record of the attempt is in the Security log (event 4625).
.
Language=Turkish
%1 için USB anahtarla oturum açma başarısız oldu (durum %2). Denemenin Windows kaydı Güvenlik günlüğündedir (olay 4625).
.

MessageId=103
Severity=Warning
SymbolicName=MSG_KEY_MISMATCH
Language=English
A USB key for %1 was plugged in, but it does not match the record on this PC: it is a copy, or an older key that was replaced. It was not used.
.
Language=Turkish
%1 için bir USB anahtar takıldı, ancak bu bilgisayardaki kayıtla eşleşmiyor: bir kopya ya da yerine yenisi oluşturulmuş eski bir anahtar. Kullanılmadı.
.

MessageId=104
Severity=Warning
SymbolicName=MSG_KEY_DAMAGED
Language=English
A USB stick with a damaged or altered key file was plugged in while %1 was signing in. It was not used.
.
Language=Turkish
%1 oturum açarken bozuk veya değiştirilmiş anahtar dosyası olan bir USB bellek takıldı. Kullanılmadı.
.

MessageId=105
Severity=Warning
SymbolicName=MSG_EVENTS_SUPPRESSED
Language=English
Too many StickIn warnings in this sign-in session; further ones are not logged until the next lock or sign-in.
.
Language=Turkish
Bu oturum açma ekranında çok fazla StickIn uyarısı oluştu; sonrakiler bir sonraki kilitlemeye veya oturum açmaya kadar kaydedilmiyor.
.

; // ---- StickInKey.exe ----

MessageId=200
Severity=Informational
SymbolicName=MSG_KEY_CREATED
Language=English
A USB key was created for %1 by %2. Older USB keys of this user no longer work.
.
Language=Turkish
%2, %1 için bir USB anahtar oluşturdu. Bu kullanıcının eski USB anahtarları artık çalışmaz.
.

MessageId=201
Severity=Informational
SymbolicName=MSG_KEY_REMOVED
Language=English
The USB key sign-in of %1 was removed by %2.
.
Language=Turkish
%2, %1 kullanıcısının USB anahtarla girişini kaldırdı.
.
