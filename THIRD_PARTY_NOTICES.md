# Avisos de terceiros

O VitaDrop usa as bibliotecas abaixo. O VPK distribuído nas releases inclui Mbed TLS, QR Code Generator, libvita2d e as bibliotecas do VitaSDK (newlib, libpng, zlib), ligadas estaticamente.

| Componente | Uso | Licença |
| --- | --- | --- |
| [Mbed TLS 3.6.2](https://github.com/Mbed-TLS/mbedtls) | TLS, SHA-256, certificado X.509 do receptor | Apache License 2.0 ([texto](https://www.apache.org/licenses/LICENSE-2.0)). Copyright The Mbed TLS Contributors. |
| [QR Code Generator v1.8.0](https://github.com/nayuki/QR-Code-generator) | QR Code de pareamento no Vita | MIT. Copyright (c) Project Nayuki. |
| [libvita2d](https://github.com/xerpi/libvita2d) | Desenho da interface no Vita | MIT. Copyright (c) Sergi Granell (xerpi). |
| [VitaSDK](https://vitasdk.org/) | Toolchain e bibliotecas do sistema (newlib, libpng, zlib) | Licenças dos respectivos projetos: newlib (BSD e similares), libpng (libpng license), zlib (zlib license). |
| [VitaDeploy](https://github.com/SKGleba/VitaDeploy) | Modelo do `head.bin` em `receiver/src/infrastructure/package_head.c` | MIT. Copyright (c) 2021 skgleba. |
| [Lucide](https://lucide.dev/) | Ícones do mockup em `mockup/` | ISC. Ver `mockup/LUCIDE-LICENSE.txt`. |

O app do iPhone usa apenas frameworks da Apple: SwiftUI, Foundation, CryptoKit, Security, VisionKit e SQLite.

Mbed TLS é distribuído sem modificações no código-fonte. A compilação só altera opções de configuração em `scripts/setup-deps.sh`.

## Licença MIT (QR Code Generator, libvita2d, VitaDeploy)

> Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"), to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense, and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
>
> The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
>
> THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY, FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY, WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
