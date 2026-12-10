/*
 *  Copyright 2026 Diligent Graphics LLC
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

#include <webgpu/webgpu.h>

#include "GPUTestingEnvironment.hpp"
#include "../../../../Graphics/GraphicsEngineWebGPU/include/WebGPUResourceBase.hpp"

#include "gtest/gtest.h"

using namespace Diligent;
using namespace Diligent::Testing;

namespace
{

// Drive the same completion and mapping code as staging buffers and textures
// without relying on the driver to reject a map or deliver callbacks out of order.
class TestReadback final : public WebGPUResourceBase
{
public:
    TestReadback() :
        WebGPUResourceBase{*GPUTestingEnvironment::GetInstance()->GetSwapChain()->GetCurrentBackBufferRTV(), 1}
    {
        m_MappedData.resize(4);
    }

    const Uint8* GetSnapshot() const { return m_MappedData.data(); }

    using WebGPUResourceBase::CompleteReadback;
    using WebGPUResourceBase::Map;
    using WebGPUResourceBase::Unmap;
};

// A failed read must hide the previous bytes without leaving the resource
// mapped. The next successful copy must be readable on the same resource.
TEST(WebGPUReadbackTest, FailureAndRecovery)
{
    TestReadback Readback;
    const Uint8  First[] = {1, 2, 3, 4};
    const Uint8  Last[]  = {5, 6, 7, 8};

    Readback.CompleteReadback(1, First);
    const void* pData = Readback.Map(MAP_READ, 0);
    ASSERT_NE(pData, nullptr);
    EXPECT_EQ(memcmp(pData, First, sizeof(First)), 0);
    Readback.Unmap();

    Readback.CompleteReadback(2, nullptr);
    EXPECT_EQ(Readback.Map(MAP_READ, 0), nullptr);

    Readback.CompleteReadback(3, Last);
    pData = Readback.Map(MAP_READ, 0);
    ASSERT_NE(pData, nullptr);
    EXPECT_EQ(memcmp(pData, Last, sizeof(Last)), 0);
    Readback.Unmap();
}

// A query ending in submission 2 can use its successful snapshot even if
// submission 3 failed first. Newly issued queries must not see older slot data.
TEST(WebGPUReadbackTest, QuerySnapshotAfterFailedResolve)
{
    TestReadback Readback;
    const Uint8  Previous[] = {1, 2, 3, 4};
    const Uint8  Current[]  = {5, 6, 7, 8};

    Readback.CompleteReadback(1, Previous);
    Readback.CompleteReadback(3, nullptr);
    EXPECT_FALSE(Readback.HasSuccessfulReadback(2));

    Readback.CompleteReadback(2, Current);
    ASSERT_TRUE(Readback.HasSuccessfulReadback(2));
    EXPECT_EQ(memcmp(Readback.GetSnapshot(), Current, sizeof(Current)), 0);
    EXPECT_FALSE(Readback.HasSuccessfulReadback(3));
    EXPECT_EQ(Readback.Map(MAP_READ, 0), nullptr);

    // A subsequent resolve covers all outstanding queries in the set.
    Readback.CompleteReadback(4, Current);
    EXPECT_TRUE(Readback.HasSuccessfulReadback(3));
}

// An older success cannot mask a newer failure, and a late failure or
// successful copy cannot invalidate or overwrite a newer successful copy.
TEST(WebGPUReadbackTest, OutOfOrderCompletions)
{
    TestReadback Readback;
    const Uint8  Older[] = {1, 2, 3, 4};
    const Uint8  Newer[] = {5, 6, 7, 8};

    Readback.CompleteReadback(2, nullptr);
    Readback.CompleteReadback(1, Older);
    EXPECT_EQ(Readback.Map(MAP_READ, 0), nullptr);

    Readback.CompleteReadback(5, Newer);
    Readback.CompleteReadback(4, nullptr);
    Readback.CompleteReadback(3, Older);
    const void* pData = Readback.Map(MAP_READ, 0);
    ASSERT_NE(pData, nullptr);
    EXPECT_EQ(memcmp(pData, Newer, sizeof(Newer)), 0);
    Readback.Unmap();
}

} // namespace
