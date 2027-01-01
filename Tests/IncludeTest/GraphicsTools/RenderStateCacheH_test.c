/*
 *  Copyright 2019-2027 Diligent Graphics LLC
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

#include "DiligentCore/Graphics/GraphicsTools/interface/RenderStateCache.h"

void TestRenderStateCacheCInterface()
{
    RenderStateCacheCreateInfo CI = {0};

    CI.pDevice           = NULL;
    CI.pArchiverFactory  = NULL;
    CI.LogLevel          = RENDER_STATE_CACHE_LOG_LEVEL_VERBOSE;
    CI.EnableHotReload   = true;
    CI.OptimizeGLShaders = true;
    CI.pReloadSource     = NULL;
    CI.CompressionMode   = ARCHIVE_COMPRESSION_MODE_FAST;

    IRenderStateCache* pCache = NULL;
    Diligent_CreateRenderStateCache(&CI, &pCache);
    IRenderStateCache_Load(pCache, (IDataBlob*)NULL, 1234, true);

    IShader* pShader = NULL;
    IRenderStateCache_CreateShader(pCache, (ShaderCreateInfo*)NULL, &pShader);

    IPipelineState* pPSO = NULL;
    IRenderStateCache_CreateGraphicsPipelineState(pCache, (GraphicsPipelineStateCreateInfo*)NULL, &pPSO);
    IRenderStateCache_CreateComputePipelineState(pCache, (ComputePipelineStateCreateInfo*)NULL, &pPSO);
    IRenderStateCache_CreateRayTracingPipelineState(pCache, (RayTracingPipelineStateCreateInfo*)NULL, &pPSO);
    IRenderStateCache_CreateTilePipelineState(pCache, (TilePipelineStateCreateInfo*)NULL, &pPSO);
    IRenderStateCache_WriteToBlob(pCache, 1234, (IDataBlob**)NULL);
    IRenderStateCache_WriteToStream(pCache, 1234, (IFileStream*)NULL);
    RenderStateCacheStats Stats;
    IRenderStateCache_GetStats(pCache, &Stats);
    IRenderStateCache_ClearStats(pCache);
    IRenderStateCache_Reset(pCache);
    IRenderStateCache_Reload(pCache, NULL, NULL);
    Uint32 Ver = IRenderStateCache_GetContentVersion(pCache);
    (void)Ver;
}
