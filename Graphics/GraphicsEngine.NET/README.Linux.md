# Linux x64 Vulkan NuGet package

Build from the root of a DiligentCore checkout with its recursive submodules initialized. The build uses CMake, a C++ compiler, Python 3, the .NET 8 SDK, and CastXML. SharpGenTools and its managed runtime are restored from NuGet. The native build fetches the dependency revisions pinned by DiligentCore.

```sh
cmake -S . -B build/linux-vulkan -DCMAKE_BUILD_TYPE=Release \
  -DDILIGENT_NO_OPENGL=ON -DDILIGENT_NO_WEBGPU=ON -DDILIGENT_NO_ARCHIVER=ON
cmake --build build/linux-vulkan --target Diligent-GraphicsEngineVk-shared --parallel

dotnet pack Graphics/GraphicsEngine.NET/Diligent-GraphicsEngine.NET.csproj \
  -c Release -p:DiligentLinuxVulkan=true \
  -p:DiligentVulkanLibrary="$PWD/build/linux-vulkan/Graphics/GraphicsEngineVulkan/libGraphicsEngineVk.so" \
  -o build/linux-vulkan/packages
```

Use a single-configuration CMake generator for these paths. Set `CastXmlPath` and `DiligentCastXmlCompiler` to absolute paths if CastXML and GCC are installed outside `/usr/bin`. The package version defaults to `0.1.0-preview` and can be set with `-p:PackageVersion=...`.

The package ID is `DiligentGraphics.DiligentEngine.Core.Linux`. Restore it from a local NuGet feed in a .NET 8 application targeting `linux-x64`. The application needs a Vulkan loader and an installed Vulkan ICD, such as a GPU driver or Mesa lavapipe. Build the native library on the oldest glibc distribution you intend to support and test the package there before distributing it.
