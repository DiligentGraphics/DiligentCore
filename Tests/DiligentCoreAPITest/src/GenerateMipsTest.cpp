/*
 *  Copyright 2019-2027 Diligent Graphics LLC
 *  Copyright 2015-2019 Egor Yusov
 *
 *  Licensed under the Apache License, Version 2.0 (the "License");
 *  you may not use this file except in compliance with the License.
 *  You may obtain a copy of the License at
 *
 *      http://www.apache.org/licenses/LICENSE-2.0
 *
 *  Unless required by applicable law or agreed to in writing, software
 *  distributed under the License is distributed on an "AS IS" BASIS,
 *  WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *  See the License for the specific language governing permissions and
 *  limitations under the License.
 *
 *  In no event and under no legal theory, whether in tort (including negligence),
 *  contract, or otherwise, unless required by applicable law (such as deliberate
 *  and grossly negligent acts) or agreed to in writing, shall any Contributor be
 *  liable for any damages, including any direct, indirect, special, incidental,
 *  or consequential damages of any character arising as a result of this License or
 *  out of the use or inability to use the software (including but not limited to damages
 *  for loss of goodwill, work stoppage, computer failure or malfunction, or any and
 *  all other commercial damages or losses), even if such Contributor has been advised
 *  of the possibility of such damages.
 */

#include <array>
#include <vector>

#include "Float16.hpp"
#include "GPUTestingEnvironment.hpp"
#include "GraphicsAccessories.hpp"

#include "gtest/gtest.h"

using namespace Diligent;
using namespace Diligent::Testing;

namespace
{

TEST(GenerateMipsTest, GenerateMips)
{
    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv     = GPUTestingEnvironment::GetInstance();
    auto* pDevice  = pEnv->GetDevice();
    auto* pContext = pEnv->GetDeviceContext();

    TEXTURE_FORMAT TestFormats[] = //
        {
            TEX_FORMAT_RGBA8_UNORM,
            TEX_FORMAT_RGBA8_UNORM_SRGB,
            TEX_FORMAT_RGBA32_FLOAT,
            TEX_FORMAT_R11G11B10_FLOAT,
        };

    for (size_t f = 0; f < _countof(TestFormats); ++f)
    {
        // On Vulkan we use blit operation for mips generation, , but this is not supported for the R11G11B10_FLOAT format on Ubuntu 20.04
        if (pDevice->GetDeviceInfo().IsVulkanDevice() && (TestFormats[f] == TEX_FORMAT_R11G11B10_FLOAT))
            continue;

        TextureDesc TexDesc;
        TexDesc.Name      = "Mips generation test texture";
        TexDesc.Type      = RESOURCE_DIM_TEX_2D;
        TexDesc.Format    = TestFormats[f];
        TexDesc.Width     = 128 + 6;
        TexDesc.Height    = 128 + 5;
        TexDesc.BindFlags = BIND_SHADER_RESOURCE;
        TexDesc.MipLevels = 6;
        TexDesc.Usage     = USAGE_DEFAULT;
        TexDesc.MiscFlags = MISC_TEXTURE_FLAG_GENERATE_MIPS;

        std::vector<Uint8> ZeroData(TexDesc.Width * TexDesc.Height * 16);

        {
            RefCntAutoPtr<ITexture>        pTex;
            std::vector<TextureSubResData> SubresData(TexDesc.MipLevels);
            for (auto& MipLevelData : SubresData)
            {
                MipLevelData.pData  = ZeroData.data();
                MipLevelData.Stride = TexDesc.Width * 16;
            }
            TextureData InitData{SubresData.data(), TexDesc.MipLevels};

            pDevice->CreateTexture(TexDesc, &InitData, &pTex);
            ASSERT_NE(pTex, nullptr) << "Failed to create texture: " << TexDesc;

            pContext->GenerateMips(pTex->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));

            TextureViewDesc ViewDesc{nullptr, TEXTURE_VIEW_SHADER_RESOURCE, RESOURCE_DIM_TEX_2D_ARRAY};
            ViewDesc.MostDetailedMip = 1;
            ViewDesc.NumMipLevels    = 3;
            ViewDesc.Flags           = TEXTURE_VIEW_FLAG_ALLOW_MIP_MAP_GENERATION;
            RefCntAutoPtr<ITextureView> pTexView;
            pTex->CreateView(ViewDesc, &pTexView);
            ASSERT_NE(pTexView, nullptr) << "Failed to create SRV for texture: " << TexDesc;
            pContext->GenerateMips(pTexView);
        }

        TexDesc.Name      = "Mips generation test texture array";
        TexDesc.Type      = RESOURCE_DIM_TEX_2D_ARRAY;
        TexDesc.ArraySize = 16;
        {
            std::vector<TextureSubResData> SubresData(TexDesc.MipLevels * TexDesc.ArraySize);
            for (auto& MipLevelData : SubresData)
            {
                MipLevelData.pData  = ZeroData.data();
                MipLevelData.Stride = TexDesc.Width * 16;
            }
            TextureData InitData{SubresData.data(), TexDesc.MipLevels * TexDesc.ArraySize};

            RefCntAutoPtr<ITexture> pTex;
            pDevice->CreateTexture(TexDesc, &InitData, &pTex);
            ASSERT_NE(pTex, nullptr) << "Failed to create texture array: " << TexDesc;

            TextureViewDesc ViewDesc{nullptr, TEXTURE_VIEW_SHADER_RESOURCE, RESOURCE_DIM_TEX_2D_ARRAY};
            ViewDesc.FirstArraySlice = 2;
            ViewDesc.NumArraySlices  = 5;
            ViewDesc.MostDetailedMip = 1;
            ViewDesc.NumMipLevels    = 5;
            if (pDevice->GetDeviceInfo().Type == RENDER_DEVICE_TYPE_D3D11)
            {
                // The appears to be a bug in D3D11 Warp: the warp crashes if
                // the view addresses only a subset of mip levels
                ViewDesc.MostDetailedMip = 0;
                ViewDesc.NumMipLevels    = TexDesc.MipLevels;
            }

            ViewDesc.Flags = TEXTURE_VIEW_FLAG_ALLOW_MIP_MAP_GENERATION;
            RefCntAutoPtr<ITextureView> pTexView;
            pTex->CreateView(ViewDesc, &pTexView);
            ASSERT_NE(pTexView, nullptr) << "Failed to create SRV for texture array: " << TexDesc;
            pContext->GenerateMips(pTexView);

            pContext->GenerateMips(pTex->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));
        }
    }
}

TEST(GenerateMipsTest, NonPowerOfTwoMipContents)
{
    GPUTestingEnvironment::ScopedReset EnvironmentAutoReset;

    auto* pEnv     = GPUTestingEnvironment::GetInstance();
    auto* pDevice  = pEnv->GetDevice();
    auto* pContext = pEnv->GetDeviceContext();

    // 35x41 -> 17x20 -> 8x10 -> 4x5 -> 2x2 -> 1x1 exercises all three odd-size
    // cases. The second compute dispatch reads mip 1 and must write both mips 2 and 3.
    TextureDesc Desc;
    Desc.Name      = "Non-power-of-two mip chain";
    Desc.Type      = RESOURCE_DIM_TEX_2D;
    Desc.Format    = TEX_FORMAT_RGBA16_FLOAT;
    Desc.Width     = 35;
    Desc.Height    = 41;
    Desc.MipLevels = ComputeMipLevelsCount(Desc);
    Desc.BindFlags = BIND_SHADER_RESOURCE;
    Desc.MiscFlags = MISC_TEXTURE_FLAG_GENERATE_MIPS;

    // A centered filter preserves the UV gradient at every level. Initialize lower
    // levels to transparent black so that skipped writes are visible in alpha.
    const auto TexelCenter = [](Uint32 Coord, Uint32 Size) {
        return (static_cast<float>(Coord) + 0.5f) / static_cast<float>(Size);
    };
    using Pixel = std::array<Float16, 4>;
    std::vector<Pixel> Pixels(Desc.Width * Desc.Height);
    for (Uint32 y = 0; y < Desc.Height; ++y)
    {
        for (Uint32 x = 0; x < Desc.Width; ++x)
        {
            Pixels[y * Desc.Width + x] = {Float16{TexelCenter(x, Desc.Width)}, Float16{TexelCenter(y, Desc.Height)}, Float16{0.f}, Float16{1.f}};
        }
    }
    const std::vector<Pixel>       Zeroes(Pixels.size());
    std::vector<TextureSubResData> Subresources(Desc.MipLevels, TextureSubResData{Zeroes.data(), Desc.Width * sizeof(Pixel)});
    Subresources[0].pData = Pixels.data();
    const TextureData InitData{Subresources.data(), Desc.MipLevels};
    auto              pTexture = pEnv->CreateTexture(Desc, &InitData);
    ASSERT_NE(pTexture, nullptr);
    pContext->GenerateMips(pTexture->GetDefaultView(TEXTURE_VIEW_SHADER_RESOURCE));

    Desc.Name           = "Mip chain readback";
    Desc.Usage          = USAGE_STAGING;
    Desc.BindFlags      = BIND_NONE;
    Desc.MiscFlags      = MISC_TEXTURE_FLAG_NONE;
    Desc.CPUAccessFlags = CPU_ACCESS_READ;
    auto pReadback      = pEnv->CreateTexture(Desc);
    ASSERT_NE(pReadback, nullptr);

    CopyTextureAttribs Copy{pTexture, RESOURCE_STATE_TRANSITION_MODE_TRANSITION, pReadback, RESOURCE_STATE_TRANSITION_MODE_TRANSITION};
    for (Uint32 Mip = 1; Mip < Desc.MipLevels; ++Mip)
    {
        Copy.SrcMipLevel = Mip;
        Copy.DstMipLevel = Mip;
        pContext->CopyTexture(Copy);
    }
    pContext->WaitForIdle();

    // Native mip generators can use different filters for odd dimensions. For example,
    // D3D11 WARP drops the trailing texel. Check the centered gradient on the compute paths.
    const auto      DeviceType   = pDevice->GetDeviceInfo().Type;
    const bool      CheckCenters = DeviceType == RENDER_DEVICE_TYPE_WEBGPU || DeviceType == RENDER_DEVICE_TYPE_D3D12;
    const MAP_FLAGS MapFlags     = DeviceType == RENDER_DEVICE_TYPE_D3D11 ? MAP_FLAG_NONE : MAP_FLAG_DO_NOT_WAIT;
    for (Uint32 Mip = 1; Mip < Desc.MipLevels; ++Mip)
    {
        SCOPED_TRACE(Mip);
        const MipLevelProperties Size = GetMipLevelProperties(Desc, Mip);
        MappedTextureSubresource Mapped;
        pContext->MapTextureSubresource(pReadback, Mip, 0, MAP_READ, MapFlags, nullptr, Mapped);
        ASSERT_NE(Mapped.pData, nullptr);
        for (Uint32 y = 0; y < Size.LogicalHeight; ++y)
        {
            const auto* pRow = reinterpret_cast<const Pixel*>(static_cast<const Uint8*>(Mapped.pData) + y * Mapped.Stride);
            for (Uint32 x = 0; x < Size.LogicalWidth; ++x)
            {
                EXPECT_EQ(static_cast<float>(pRow[x][3]), 1.f);
                if (CheckCenters)
                {
                    // Allow for bilinear filtering precision and accumulated FP16 rounding.
                    constexpr float Tolerance = 0.003f;
                    EXPECT_NEAR(static_cast<float>(pRow[x][0]), TexelCenter(x, Size.LogicalWidth), Tolerance);
                    EXPECT_NEAR(static_cast<float>(pRow[x][1]), TexelCenter(y, Size.LogicalHeight), Tolerance);
                }
            }
        }
        pContext->UnmapTextureSubresource(pReadback, Mip, 0);
    }
}

} // namespace
