# Neo98 tablet components

The Neo98 mobile application uses the GPL terms in COPYING. The repository
contains the build recipes, local changes and the individual notices in
LICENSES. The tablet release includes an archive of the corresponding
third-party sources. Windows, applications, games and system images are
provided separately by the user.

## Shared components

* Flutter and Dart provide the application shell. See Flutter.txt, the
  Flutter asset NOTICES file and mobile/pubspec.lock for dependencies.
* The x86 interpreter uses Unicorn 2.1.4, including QEMU code, and the
  QEMU 5.0.1 TCG interpreter. See the Unicorn notices and COPYING, the
  pins in unicorn/dependencies.json, ios/dependencies.py and the patches
  applied by ios/tci_variants.py and the other ios/tci_*.py modules.
* DOSBox Pure provides the DOS backend with the dynamic recompiler off.
  See the DOSBox Pure notices, the source pins and ios/dependencies.py.
* FreeType 2.14.1 is used for fonts from the user's system. See FreeType.txt
  and the license files in the source archive. The minizip unzip reader
  is from zlib 1.3.1. See Minizip.txt and zlib.txt.

## Graphics and other platform components

Apple uses the system Metal, audio, display and file access frameworks.
Android uses the system Vulkan loader and audio and window APIs. The ARM64
dual-engine Android build adds FEXCore and its dependencies as pinned by
fex/dependencies.json. The Android compiler for programmable shaders uses
the glslang frontend and SPIR-V emitter from NDK 28.2.13676358. The runtime
does not link the shaderc combined archive or SPIRV-Tools. The NDK glslc
executable is a build tool for static modules. See the Android notices
for FEX, glslang and the NDK runtime libraries.
