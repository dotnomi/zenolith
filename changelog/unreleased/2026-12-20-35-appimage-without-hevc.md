---
type: improved
title: The AppImage leaves out the patented HEVC codec
title_de: Das AppImage verzichtet auf den patentierten HEVC-Codec
---
The AppImage and the portable build no longer bring the HEVC codec, which is covered by patents.
To open HEIC photos, install the HEVC plugin of libheif with your package manager
(libheif-plugin-libde265 on Ubuntu, libheif-freeworld from RPM Fusion on Fedora): the AppImage
finds it on its own and tells you when it is missing. AVIF, which uses the royalty-free AV1 codec,
works as before.
<!-- de -->
Das AppImage und die portable Version bringen den patentierten HEVC-Codec nicht mehr mit. Um
HEIC-Fotos zu öffnen, installieren Sie das HEVC-Plugin von libheif mit Ihrer Paketverwaltung
(libheif-plugin-libde265 unter Ubuntu, libheif-freeworld aus RPM Fusion unter Fedora): Das AppImage
findet es selbst und weist darauf hin, wenn es fehlt. AVIF mit dem lizenzfreien AV1-Codec
funktioniert wie bisher.
