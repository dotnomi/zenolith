---
type: improved
title: License notices in the AppImage, and a smaller AppImage
title_de: Lizenzhinweise im AppImage und ein kleineres AppImage
---
The AppImage and the portable build now contain the license texts of every library they bring,
with a list of their versions and where their source code is (THIRD-PARTY-NOTICES.txt). They also
no longer bundle curl, GnuTLS, libssh, LDAP and other libraries that only came along for the proxy
settings: Zenolith uses the proxy library of your system when it has one, and otherwise the usual
proxy environment variables.
<!-- de -->
Das AppImage und die portable Version enthalten jetzt die Lizenztexte aller mitgelieferten
Bibliotheken, mit einer Liste ihrer Versionen und wo ihr Quellcode zu finden ist
(THIRD-PARTY-NOTICES.txt). Außerdem bringen sie curl, GnuTLS, libssh, LDAP und weitere Bibliotheken
nicht mehr mit, die nur für die Proxy-Einstellungen dabei waren: Zenolith nutzt die
Proxy-Bibliothek Ihres Systems, wenn vorhanden, und sonst die üblichen Proxy-Umgebungsvariablen.
