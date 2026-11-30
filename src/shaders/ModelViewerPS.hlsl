#include "common.hlsli"

Texture2D TexAlbedo     : register(t0);
Texture2D TexBump       : register(t1);
SamplerState Sampler0   : register(s0);

// Scale-invariant cotangent frame adapted from 4A Engine ReduxSDK sload.h (Schuler 2013)
// for MetroEX right-handed view space (+X right, +Y up, +Z toward camera) with DX11 screen derivatives (+Y down).
// Uses rsqrt(max(|T|^2, |B|^2)) so close-ups (down to 5mm) NEVER hit a pixel-area cutoff like absDet < 1e-6.
bool BuildCotangentFrame(float3 baseNormal, float3 viewPos, float2 uv, out float3 outT, out float3 outB) {
    float3 dp1 = ddx_fine(viewPos);
    float3 dp2 = ddy_fine(viewPos);
    float2 duv1 = ddx_fine(uv);
    float2 duv2 = ddy_fine(uv);

    float3 dp2perp = cross(dp2, baseNormal);
    float3 dp1perp = cross(baseNormal, dp1);

    // In RH view space + DX11 screen Y-down, det = dot(dp1, cross(dp2, N)) is negative on front-facing surfaces.
    // Multiplying by sgn aligns +T with +dU and +B with +dV regardless of handedness or UV mirroring.
    float det = dot(dp1, dp2perp);
    float sgn = (det < 0.0f) ? -1.0f : 1.0f;

    float3 T = (dp2perp * duv1.x + dp1perp * duv2.x) * sgn;
    float3 B = (dp2perp * duv1.y + dp1perp * duv2.y) * sgn;

    float maxLenSq = max(dot(T, T), dot(B, B));
    if (maxLenSq < 1e-30f) {
        outT = float3(1.0f, 0.0f, 0.0f);
        outB = float3(0.0f, -1.0f, 0.0f);
        return false;
    }
    float invMax = rsqrt(maxLenSq);
    outT = T * invMax;
    outB = B * invMax;
    return true;
}

// Authentic 4A Engine Redux *_bump normal reconstruction (sload.h:154-166):
//   R = specular curve/power (scurve), G = specular mask/intensity (gloss), B = 0, A = height.
//   4-tap central difference in UV space avoids 2x2 screen-derivative blockiness and distance cutoffs.
float3 PerturbNormalFrom4ABump(float3 baseNormal, float3 viewPos, float2 uv, float bumpHeight, out float4 centerSample) {
    centerSample = TexBump.Sample(Sampler0, uv);

    float3 T, B;
    if (!BuildCotangentFrame(baseNormal, viewPos, uv, T, B)) {
        return baseNormal;
    }

    uint texW = 1024u;
    uint texH = 1024u;
    TexBump.GetDimensions(texW, texH);
    float2 stepUV = 1.0f / max(float2((float)texW, (float)texH), float2(64.0f, 64.0f));

    // 4-tap central finite difference on Alpha (Height) channel:
    //   hL - hR = -dH/dU  (convex left slope tilts along -T)
    //   hU - hD = -dH/dV  (convex top slope tilts along -B, where +V/+B points down in DX UV)
    float hL = TexBump.Sample(Sampler0, uv + float2(-stepUV.x, 0.0f)).a;
    float hR = TexBump.Sample(Sampler0, uv + float2( stepUV.x, 0.0f)).a;
    float hU = TexBump.Sample(Sampler0, uv + float2(0.0f, -stepUV.y)).a;
    float hD = TexBump.Sample(Sampler0, uv + float2(0.0f,  stepUV.y)).a;

    float bh = (bumpHeight > 0.001f) ? clamp(bumpHeight, 0.015f, 0.60f) : 0.12f;
    float slopeScale = bh * 72.0f;
    float2 tsXY = float2(hL - hR, hU - hD) * slopeScale;

    // Clamp extreme 1-texel discontinuities (~51 deg max tilt) so BC3 seams/hair cards never invert normals
    float xyLen = length(tsXY);
    const float maxSlope = 1.25f;
    if (xyLen > maxSlope) {
        tsXY *= (maxSlope / xyLen);
    }

    return normalize(T * tsXY.x + B * tsXY.y + baseNormal);
}

float3 PerturbNormalFromTangentMap(float3 baseNormal, float3 viewPos, float2 uv, float3 mapNormal) {
    float3 T, B;
    if (!BuildCotangentFrame(baseNormal, viewPos, uv, T, B)) {
        return baseNormal;
    }
    return normalize(T * mapNormal.x + B * mapNormal.y + baseNormal * mapNormal.z);
}

float4 main(VSOutput IN) : SV_Target0 {
    float4 albedo = TexAlbedo.Sample(Sampler0, IN.uv);
    int shadingMode = (int)(CamParams.z + 0.5f);
    int bumpMode = (int)(CamParams.w + 0.5f);
    int alphaMode = (int)(MatParams.x + 0.5f);
    float opacity = MatParams.y;
    float glowOn = MatParams.z;
    bool fxEnabled = (RenderFlags.x > 0.5f);
    bool a2cActive = (RenderFlags.y > 0.5f);
    int alphaOverride = (int)(RenderFlags.z + 0.5f); // 0=Auto, 1=ForceOpaque, 2=ForceCutout, 3=ForceSoftBlend
    float angleFadeAmt = saturate(RenderFlags.w);
    float alphaCutoff = clamp(AlphaParams.x, 0.0f, 0.98f);
    float opacityScale = clamp(AlphaParams.y, 0.05f, 1.0f);
    float edgeSmooth = clamp(AlphaParams.z, 0.0f, 2.0f);

    // 2D Billboard Flame Sprite (part_zazgig RGB additive), Glow Halo Sprite (part_glow RGBA additive),
    // and Anomaly Plasma/Spark Sprite (part_anomalies / part_iskry / part_expl_star premultiplied by alpha)
    if (alphaMode == 7) {
        float3 flameCol = albedo.rgb * MatParams.yzw * opacityScale;
        return float4(flameCol, 1.0f);
    }
    if (alphaMode == 8) {
        float3 glowCol = albedo.rgb * MatParams.yzw * opacityScale;
        return float4(glowCol, saturate(albedo.a * 0.45f * opacityScale));
    }
    if (alphaMode == 10) {
        // Additive alpha-masked particle sprite (e.g., anomaly plasma orb / sparks / star)
        float3 partCol = albedo.rgb * albedo.a * MatParams.yzw * opacityScale;
        return float4(partCol, saturate(albedo.a * opacityScale));
    }

    // If user disabled FX Shaders, inspect FX geometry as standard PBR/Albedo mesh
    if (!fxEnabled && alphaMode >= 11 && alphaMode <= 18) {
        alphaMode = 0;
    }

    // Apply user Alpha Override Mode (only on standard/blended/cutout meshes, never breaking sprite billboards)
    if (alphaOverride == 1) {
        // Force Opaque (Alpha OFF)
        if (alphaMode == 1 || alphaMode == 2 || alphaMode == 19) {
            alphaMode = 0;
        }
    } else if (alphaOverride == 2) {
        // Force Cutout (Alpha-Test / A2C)
        if (alphaMode == 0 || alphaMode == 19) {
            alphaMode = 1;
        }
    } else if (alphaOverride == 3) {
        // Force Soft Alpha Blend
        if (alphaMode == 1) {
            alphaMode = 19;
        }
    }

    // =========================================================================
    // Official 4A Engine Redux FX Shaders (ported from ReduxSDK deffer_fwd_base.h, lightplanes.fx, eff_tbolt.fx)
    // Skip FX custom shading when user turned FX OFF or in Clay(3), Normals(2), or UV Checker(4) modes
    // =========================================================================
    if (fxEnabled && alphaMode >= 11 && alphaMode <= 18 && shadingMode != 2 && shadingMode != 3 && shadingMode != 4) {
        float fxT = FxParams.x;
        float vpW = max(FxParams.y, 1.0f);
        float vpH = max(FxParams.z, 1.0f);
        float3 viewDirFx = normalize(-IN.viewPos);
        float3 normFx = normalize(IN.normal.xyz);
        float absNDotV = abs(dot(normFx, viewDirFx));
        float angleMod = lerp(1.0f, pow(saturate(absNDotV), 0.7f + angleFadeAmt * 2.4f), angleFadeAmt);
        float normalFade = saturate(absNDotV * 2.8f) * angleMod;
        float vxa = saturate(IN.uv1.x);

        float2 scrUv = IN.pos.xy / float2(vpW, vpH);
        float asp = vpW / vpH;
        float2 scrUvAsp = float2(scrUv.x * asp, scrUv.y);
        float3 wPos = IN.worldPos * 0.5f;

        // 11: effects\fx_laser (fx_laser1_green.model, fx_laser2_red.model)
        //     4A packed texture fx\fx_laser1: R = speckle noise, G = beam profile, A = drifting atmospheric dust
        //     Vertex alpha vxa selects color: 0 = Crimson Red, 1 = Emerald Green
        if (alphaMode == 11) {
            float baseG = albedo.g;
            float n1 = TexAlbedo.Sample(Sampler0, scrUvAsp * 1.4f + float2(fxT * 0.14f,  fxT * 0.03f)).r;
            float n2 = TexAlbedo.Sample(Sampler0, scrUvAsp * 1.4f + float2(fxT * 0.08f, -fxT * 0.09f) + 0.2f).r;
            float speckle = n1 * n2;
            float dustXZ = TexAlbedo.Sample(Sampler0, wPos.xz * 0.45f + fxT * 0.03f).a;
            float dustYZ = TexAlbedo.Sample(Sampler0, wPos.yz * 0.37f + fxT * 0.035f).a;
            float dustBig = TexAlbedo.Sample(Sampler0, wPos.xz * 0.15f + fxT * 0.02f).a;
            float dustMod = lerp(0.55f, 1.35f, saturate(dustXZ * dustYZ * 1.6f + saturate((dustBig - 0.35f) * 1.5f) * 0.45f));

            float3 laserClr = lerp(float3(1.0f, 0.07f, 0.03f), float3(0.06f, 1.0f, 0.16f), vxa);
            float coreBloom = pow(saturate(baseG), 3.0f);
            float glowBoost = (glowOn > 0.5f) ? 1.85f : 1.0f;
            float intensity = baseG * normalFade * (0.82f + speckle * 3.8f) * dustMod * glowBoost * opacityScale;
            float3 hotCore = lerp(laserClr, float3(0.95f, 1.0f, 0.96f), coreBloom * ((glowOn > 0.5f) ? 0.58f : 0.25f));
            float3 outCol = saturate(hotCore * intensity);
            return float4(outCol, 1.0f);
        }

        // 12: effects\fx_volumetric_dust (fx_volume_cone_10m.model)
        //     Soft volumetric searchlight dust cone: G = cone gradient, A = drifting 3D dust motes, Fresnel^3 soft rim
        if (alphaMode == 12) {
            float baseG = albedo.g;
            float dustXZ = TexAlbedo.Sample(Sampler0, wPos.xz * 0.22f + fxT * 0.018f).a;
            float dustYZ = TexAlbedo.Sample(Sampler0, wPos.yz * 0.19f + fxT * 0.022f).a;
            float dustCloud = lerp(0.45f, 1.35f, saturate(dustXZ * dustYZ * 2.1f));
            float volFresnel = pow(saturate(absNDotV), 1.85f + angleFadeAmt * 1.6f);
            float3 beamTint = float3(0.84f, 0.90f, 0.96f);
            float glowBoost = (glowOn > 0.5f) ? 1.30f : 0.85f;
            float3 outCol = saturate(beamTint * baseG * dustCloud * volFresnel * 0.72f * glowBoost * opacityScale);
            return float4(outCol, 1.0f);
        }

        // 13 / 14: effects\fx_bullettrail & effects\fx_bullettrail_gold (fx_trail1.model, fx_trail2_golden.model)
        if (alphaMode == 13 || alphaMode == 14) {
            float baseG = albedo.g;
            float d1 = TexAlbedo.Sample(Sampler0, wPos.xz * 0.55f + fxT * 0.05f).a;
            float d2 = TexAlbedo.Sample(Sampler0, wPos.xz * 0.47f - fxT * 0.06f).a;
            float smokeWisp = abs(d1 - d2) * 1.4f + 0.35f;
            float n1 = TexAlbedo.Sample(Sampler0, scrUvAsp * 1.6f + float2(fxT * 0.20f, 0.0f)).a;
            float glowBoost = (glowOn > 0.5f) ? 1.55f : 0.95f;
            float3 trailCol;
            if (alphaMode == 14) {
                float core = pow(saturate(baseG), 2.4f);
                float3 goldClr = lerp(float3(1.0f, 0.44f, 0.08f), float3(1.0f, 0.92f, 0.55f), core);
                trailCol = goldClr * baseG * normalFade * (0.75f + n1 * 1.25f) * smokeWisp * glowBoost * opacityScale;
            } else {
                float3 smokeClr = float3(0.68f, 0.70f, 0.74f);
                trailCol = smokeClr * baseG * normalFade * smokeWisp * glowBoost * opacityScale;
            }
            return float4(saturate(trailCol), 1.0f);
        }

        // 15: geometry\add_fade_by_normal & special\add_fresnel (fx_tracer1..4, fx_lazer_red, energy cards)
        if (alphaMode == 15) {
            float3 mip1 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 1.8f).rgb;
            float3 mip2 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 3.2f).rgb;
            float3 core = (glowOn > 0.5f)
                ? (albedo.rgb * 1.85f + mip1 * 0.75f + mip2 * 0.42f)
                : (albedo.rgb * 1.10f);
            float3 outCol = saturate(core * normalFade * opacity * opacityScale);
            return float4(outCol, 1.0f);
        }

        // 16: geometry\lightplanes (lightplanes.fx)
        if (alphaMode == 16) {
            float fade = saturate(albedo.a * absNDotV * angleMod * opacity * opacityScale);
            float3 outCol = (glowOn > 0.5f) ? saturate(albedo.rgb * 1.35f) : albedo.rgb;
            return float4(outCol, fade);
        }

        // 17: effects\thunderbolt (eff_tbolt.fx)
        if (alphaMode == 17) {
            float bolt = pow(saturate(absNDotV), 1.15f) * angleMod;
            float3 boltCol = float3(0.55f, 0.85f, 1.0f) * bolt * ((glowOn > 0.5f) ? 2.0f : 1.1f) * opacityScale;
            return float4(saturate(boltCol), 1.0f);
        }

        // 18: special\spider_web_lit (deffer_fwd_base.h:147-162)
        if (alphaMode == 18) {
            float scroll = fxT * 0.012f;
            float2 dist = (TexAlbedo.Sample(Sampler0, IN.uv * (-0.1f) + scroll).rg * 0.05f - 0.025f);
            float4 webBase = TexAlbedo.Sample(Sampler0, IN.uv + dist);
            float4 webDet  = TexAlbedo.Sample(Sampler0, IN.uv * (-3.5f) + dist);
            float rim = saturate(absNDotV * 4.0f) * angleMod;
            float edgeLit = saturate((1.0f - absNDotV) * 4.0f - 1.5f) * 0.25f + 0.75f;
            float webA = saturate((webBase.a + webDet.a) * 0.5f * rim * opacity * opacityScale);
            return float4(saturate(webBase.rgb * edgeLit), webA);
        }
    }

    // Soft 3-tap mip-sampled optical bloom halo for self-illuminated reticles (geometry\blended_nofade) when Emissive Glow is enabled
    float3 reticleHalo = float3(0.0f, 0.0f, 0.0f);
    float reticleHaloA = 0.0f;
    if (alphaMode == 2 && glowOn > 0.5f && shadingMode != 3 && shadingMode != 4) {
        float4 mip1 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 1.8f);
        float4 mip2 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 3.2f);
        float4 mip3 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 4.4f);
        float3 mc1 = mip1.rgb * mip1.a;
        float3 mc2 = mip2.rgb * mip2.a;
        float3 mc3 = mip3.rgb * mip3.a;
        float ml1 = max(mc1.r, max(mc1.g, mc1.b));
        float ml2 = max(mc2.r, max(mc2.g, mc2.b));
        float ml3 = max(mc3.r, max(mc3.g, mc3.b));
        float ch1 = max(mip1.r, max(mip1.g, mip1.b)) - min(mip1.r, min(mip1.g, mip1.b));
        float ch2 = max(mip2.r, max(mip2.g, mip2.b)) - min(mip2.r, min(mip2.g, mip2.b));
        float ch3 = max(mip3.r, max(mip3.g, mip3.b)) - min(mip3.r, min(mip3.g, mip3.b));
        float hm1 = smoothstep(0.08f, 0.35f, max(ch1, ml1 * 0.72f));
        float hm2 = smoothstep(0.08f, 0.35f, max(ch2, ml2 * 0.72f));
        float hm3 = smoothstep(0.08f, 0.35f, max(ch3, ml3 * 0.72f));
        reticleHalo = mc1 * hm1 * 1.45f + mc2 * hm2 * 1.25f + mc3 * hm3 * 0.85f;
        reticleHaloA = saturate(max(reticleHalo.r, max(reticleHalo.g, reticleHalo.b)) * 1.35f);
    }

    // Cutout / alpha-tested surfaces (default_aref, foliage, hair, posters, grates)
    // Supports hardware MSAA Alpha-to-Coverage with derivative-sharpened edge anti-aliasing (Valve/Ben Golus method)
    float cutoutOutAlpha = 1.0f;
    bool isCutoutMesh = (alphaMode == 1 || (alphaMode == 6 && opacity < 0.9f)) && shadingMode != 3 && shadingMode != 4;
    if (isCutoutMesh) {
        float srcA = albedo.a;
        if (angleFadeAmt > 0.005f) {
            float gndv = abs(dot(normalize(IN.normal.xyz), normalize(-IN.viewPos)));
            srcA *= lerp(1.0f, pow(saturate(gndv), 0.65f + angleFadeAmt * 2.2f), angleFadeAmt);
        }
        if (a2cActive && edgeSmooth > 0.01f) {
            float fw = max(fwidth(srcA), 1e-4f);
            float aaA = saturate((srcA - alphaCutoff) / (fw * max(edgeSmooth, 0.25f)) + 0.5f);
            if (aaA < 0.02f) {
                clip(-1.0f);
            }
            cutoutOutAlpha = saturate(aaA * opacityScale);
        } else {
            if (srcA < alphaCutoff) {
                clip(-1.0f);
            }
            cutoutOutAlpha = opacityScale;
        }
    } else if (alphaMode == 2 && shadingMode != 3 && shadingMode != 4 && albedo.a < 0.015f && reticleHaloA < 0.008f) {
        clip(-1.0f);
    } else if (alphaMode == 19 && shadingMode != 3 && shadingMode != 4 && albedo.a < 0.005f) {
        clip(-1.0f);
    }

    float3 normal = normalize(IN.normal.xyz);
    float vao = max(IN.normal.w, 0.35f);
    float specStrength = 0.12f;
    float specGloss = 0.25f;

    if (bumpMode == 1) {
        // 4A Engine Metro 2033/LL Redux *_bump (BC3/DXT5):
        //   R = specular curve/power (scurve), G = specular mask/intensity (gloss), B = 0, A = height
        float4 bump;
        normal = PerturbNormalFrom4ABump(normal, IN.viewPos, IN.uv, AlphaParams.w, bump);
        specStrength = saturate(bump.g * 1.15f + 0.04f);
        specGloss = saturate(bump.r * 0.85f + 0.12f);
    } else if (bumpMode == 2) {
        // Tangent-space normal map (*_nm)
        float4 nm = TexBump.Sample(Sampler0, IN.uv);
        float2 nxy = nm.xy * 2.0f - 1.0f;
        float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
        normal = PerturbNormalFromTangentMap(normal, IN.viewPos, IN.uv, float3(nxy, nz));
        specStrength = 0.28f;
        specGloss = 0.45f;
    }

    // Mode 1: Albedo Unlit
    if (shadingMode == 1) {
        if (alphaMode == 20 && albedo.b < 0.06f) {
            float3 gCol = lerp(float3(0.75f, 0.85f, 0.90f), float3(0.95f, 0.98f, 1.0f), albedo.a);
            return float4(gCol, saturate((0.08f + albedo.a * 0.52f) * opacityScale));
        }
        float outA = (alphaMode == 2 || alphaMode == 19) ? saturate(albedo.a * opacity * opacityScale) :
                     (alphaMode == 3 || alphaMode == 4 || alphaMode == 20) ? saturate(opacity * 0.45f * opacityScale) :
                     (alphaMode == 5) ? saturate(max(albedo.r, max(albedo.g, albedo.b)) * opacity * opacityScale) :
                     (isCutoutMesh ? cutoutOutAlpha : 1.0f);
        return float4(albedo.rgb, outA);
    }

    // Mode 2: View-space Normals visualization
    if (shadingMode == 2) {
        float3 nVis = normal;
        if (alphaMode == 20 && albedo.b < 0.06f) {
            float maskW = saturate(albedo.a * 2.5f);
            float2 nxy = (albedo.rg * 2.0f - 1.0f) * maskW;
            float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
            nVis = PerturbNormalFromTangentMap(normal, IN.viewPos, IN.uv, float3(nxy, nz));
        }
        float outA = (alphaMode == 3 || alphaMode == 4 || alphaMode == 20) ? 0.28f : ((alphaMode == 5) ? opacity : 1.0f);
        return float4(nVis * 0.5f + 0.5f, outA);
    }

    // Mode 4: Procedural UV Checker
    if (shadingMode == 4) {
        float2 tile = floor(IN.uv * 16.0f);
        float checker = fmod(abs(tile.x + tile.y), 2.0f);
        float3 uvCol = lerp(float3(0.14f, 0.16f, 0.20f), float3(0.82f, 0.54f, 0.20f), checker);
        uvCol = lerp(uvCol, float3(frac(IN.uv.x), frac(IN.uv.y), 0.35f), 0.35f);
        float outA = (alphaMode == 3 || alphaMode == 4 || alphaMode == 20) ? 0.35f : 1.0f;
        return float4(uvCol, outA);
    }

    // 3-point studio lighting in view space (key + cool fill + rim + hemisphere ambient + specular)
    float3 viewDir = normalize(-IN.viewPos);
    float3 keyDir  = normalize(float3(0.55f, 0.65f, 0.52f));
    float3 fillDir = normalize(float3(-0.65f, 0.25f, 0.40f));

    // Double-sided glass / hair / reticle / lit blended normal alignment toward camera
    if (((alphaMode >= 1 && alphaMode <= 4) || alphaMode == 19 || alphaMode == 20) && dot(normal, viewDir) < 0.0f) {
        normal = -normal;
    }

    float nDotKey  = max(dot(normal, keyDir), 0.0f);
    float nDotFill = max(dot(normal, fillDir), 0.0f);
    float fresnel  = pow(1.0f - saturate(dot(normal, viewDir)), 2.6f);
    float rim      = fresnel * 0.24f;
    float hemi     = normal.y * 0.5f + 0.5f;

    // Geometric / Toksvig specular anti-aliasing: damp sub-pixel specular fireflies where normals vary rapidly across a 2x2 quad
    float3 dNdx = ddx(normal);
    float3 dNdy = ddy(normal);
    float normalVar = dot(dNdx, dNdx) + dot(dNdy, dNdy);
    float specAaFactor = 1.0f / (1.0f + normalVar * 6.0f);
    float effGloss = specGloss * specAaFactor;
    float effSpecStrength = specStrength * lerp(0.45f, 1.0f, specAaFactor);

    float3 halfKey = normalize(keyDir + viewDir);
    float specPower = lerp(10.0f, 84.0f, effGloss);
    float spec = pow(max(dot(normal, halfKey), 0.0f), specPower) * effSpecStrength * nDotKey;

    float3 diffuseLight =
        lerp(float3(0.24f, 0.26f, 0.30f), float3(0.38f, 0.40f, 0.44f), hemi) +
        float3(0.84f, 0.81f, 0.77f) * nDotKey +
        float3(0.26f, 0.32f, 0.42f) * nDotFill +
        float3(0.52f, 0.58f, 0.66f) * rim;

    // Mode 3: Matcap Clay (sculptural inspection without diffuse texture noise)
    float3 baseColor = (shadingMode == 3) ? float3(0.68f, 0.66f, 0.63f) : albedo.rgb;
    float3 finalColor = saturate(baseColor * diffuseLight * vao + float3(0.95f, 0.90f, 0.82f) * spec);

    // Self-lit opaque/cutout surfaces (geometry\selflight*, special\glow_from_bump: watch LEDs, tritium dots, laser emitters, lamps)
    if (alphaMode == 6 && shadingMode != 3) {
        if (glowOn > 0.5f) {
            float3 mipGlow = TexAlbedo.SampleLevel(Sampler0, IN.uv, 2.2f).rgb;
            finalColor = saturate(finalColor + albedo.rgb * 1.65f + mipGlow * 0.55f);
        }
        return float4(finalColor, isCutoutMesh ? cutoutOutAlpha : 1.0f);
    }

    // Lit world alpha-blended surfaces (geometry\blended_lit skybox panoramas like big_background.model, decals, soft-blended foliage)
    // Clean studio PBR lighting with ZERO reticle HDR bloom, plus user Opacity / Cutoff / Angle-Fade control!
    if (alphaMode == 19) {
        if (shadingMode == 3) {
            return float4(finalColor, saturate(0.55f * opacityScale));
        }
        float litA = albedo.a * opacity * opacityScale;
        if (alphaOverride == 3 && alphaCutoff > 0.01f) {
            float feather = max(0.04f, edgeSmooth * 0.16f);
            litA = smoothstep(max(0.0f, alphaCutoff - feather), min(1.0f, alphaCutoff + feather), albedo.a) * opacity * opacityScale;
        }
        if (angleFadeAmt > 0.005f) {
            float ndv = abs(dot(normal, viewDir));
            litA *= lerp(1.0f, pow(saturate(ndv), 0.7f + angleFadeAmt * 2.2f), angleFadeAmt);
        }
        return float4(finalColor, saturate(litA));
    }

    // Self-illuminated alpha-blended reticles & dials (geometry\blended_nofade)
    if (alphaMode == 2) {
        if (shadingMode == 3) {
            return float4(finalColor, 0.35f);
        }
        if (glowOn > 0.5f) {
            float coreMax = max(albedo.r, max(albedo.g, albedo.b));
            float coreMin = min(albedo.r, min(albedo.g, albedo.b));
            float coreChrom = coreMax - coreMin;
            float emWeight = smoothstep(0.08f, 0.36f, max(coreChrom, coreMax * 0.68f));
            // Keep black etched scope crosshairs crisp & unlit, while illuminating colored/bright collimator & reticle marks with HDR glow + soft bloom halo
            float3 hotCore = (emWeight * emWeight) * float3(0.26f, 0.12f, 0.05f) * saturate(albedo.rgb * 2.0f + 0.25f);
            float3 coreLit = albedo.rgb * lerp(1.0f, 3.20f, emWeight) + hotCore;
            float coreA = saturate(albedo.a * opacity * opacityScale);
            float outA = saturate(max(coreA, reticleHaloA * 0.92f * opacityScale));
            float3 outCol = saturate(lerp(reticleHalo * 1.45f, coreLit + reticleHalo * 0.90f, saturate(coreA * 1.35f)));
            return float4(outCol, outA);
        }
        float outA = saturate(albedo.a * opacity * opacityScale);
        return float4(finalColor, outA);
    }

    // 4A Gasmask visor glass (act34_maska_d_* / ui_maska_d_* packed R/G = 2D refraction normal, B = 0, A = crack mask)
    if (alphaMode == 20) {
        if (shadingMode != 3 && albedo.b < 0.06f) {
            float crackMask = saturate(albedo.a);
            float maskW = saturate(crackMask * 2.5f);
            float2 nxy = (albedo.rg * 2.0f - 1.0f) * maskW;
            float nz = sqrt(saturate(1.0f - dot(nxy, nxy)));
            float3 gNormal = PerturbNormalFromTangentMap(normal, IN.viewPos, IN.uv, float3(nxy, nz));
            if (dot(gNormal, viewDir) < 0.0f) {
                gNormal = -gNormal;
            }
            float gFresnel = pow(1.0f - saturate(dot(gNormal, viewDir)), 2.5f);
            float gSpec = pow(max(dot(gNormal, halfKey), 0.0f), 96.0f) * 0.95f;
            float crackEdge = saturate(length(nxy) * 1.45f + crackMask * 0.65f);
            float3 cleanGlass = lerp(float3(0.42f, 0.50f, 0.56f), float3(0.78f, 0.88f, 0.96f), saturate(gFresnel * 0.72f + gSpec));
            float3 crackTint  = float3(0.90f, 0.95f, 0.99f);
            float3 glassCol   = saturate(lerp(cleanGlass, crackTint, saturate(crackEdge * 0.85f)) + float3(0.95f, 0.97f, 1.0f) * gSpec);
            float baseGlassA  = 0.06f + gFresnel * (0.24f + angleFadeAmt * 0.30f);
            float crackA      = crackMask * 0.42f + length(nxy) * 0.25f;
            float glassAlpha  = saturate((baseGlassA + crackA + gSpec * 0.45f) * opacityScale);
            return float4(glassCol, min(glassAlpha, 0.72f));
        }
        float glassSpec = pow(max(dot(normal, halfKey), 0.0f), 96.0f) * 0.95f;
        float3 glassCol = lerp(baseColor * 0.45f + float3(0.10f, 0.16f, 0.20f),
                               float3(0.76f, 0.88f, 0.96f), saturate(fresnel * 0.65f + glassSpec));
        glassCol = saturate(glassCol + float3(0.95f, 0.97f, 1.0f) * glassSpec);
        float texBias = (shadingMode == 3) ? 0.5f : lerp(0.55f, 1.0f, albedo.a);
        float glassAlpha = saturate((0.08f + fresnel * (0.30f + angleFadeAmt * 0.35f)) * opacity * 1.85f * texBias + glassSpec * 0.50f) * opacityScale;
        return float4(glassCol, min(glassAlpha, 0.65f));
    }

    // Coated optical glass / reflective lens / multiply2x lens tint
    if (alphaMode == 3) {
        float glassSpec = pow(max(dot(normal, halfKey), 0.0f), 96.0f) * 0.95f;
        float3 glassCol = lerp(baseColor * 0.45f + float3(0.10f, 0.16f, 0.20f),
                               float3(0.76f, 0.88f, 0.96f), saturate(fresnel * 0.65f + glassSpec));
        glassCol = saturate(glassCol + float3(0.95f, 0.97f, 1.0f) * glassSpec);
        float texBias = (shadingMode == 3) ? 0.5f : lerp(0.55f, 1.0f, albedo.a);
        float glassAlpha = saturate((0.08f + fresnel * (0.30f + angleFadeAmt * 0.35f)) * opacity * 1.85f * texBias + glassSpec * 0.50f) * opacityScale;
        return float4(glassCol, min(glassAlpha, 0.65f));
    }

    // Screen-space refraction / distort helper mesh (subtle crystal-clear glass glint)
    if (alphaMode == 4) {
        float glassSpec = pow(max(dot(normal, halfKey), 0.0f), 110.0f) * 0.70f;
        float3 glintCol = saturate(float3(0.62f, 0.78f, 0.90f) * (0.28f + fresnel * 0.55f) + float3(0.95f, 0.98f, 1.0f) * glassSpec);
        float glintAlpha = saturate(0.03f + fresnel * 0.14f + glassSpec * 0.35f) * opacityScale;
        return float4(glintCol, min(glintAlpha, 0.30f));
    }

    // Additive shaders (eye_add cornea highlight vs weapon add_reddot / envg / tihar illuminated reticles)
    if (alphaMode == 5) {
        if (opacity <= 0.25f) {
            return float4(finalColor, opacity);
        }
        if (shadingMode == 3) {
            return float4(0.0f, 0.0f, 0.0f, 0.0f);
        }
        if (glowOn > 0.5f) {
            float3 mip1 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 1.8f).rgb;
            float3 mip2 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 3.2f).rgb;
            float3 mip3 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 4.4f).rgb;
            float3 emissive = saturate(albedo.rgb * 3.10f + mip1 * 1.25f + mip2 * 0.95f + mip3 * 0.55f);
            float lum = max(emissive.r, max(emissive.g, emissive.b));
            float baseA = (albedo.a > 0.02f && albedo.a < 0.99f) ? albedo.a : max(albedo.r, max(albedo.g, albedo.b));
            float outA = saturate(max(baseA, lum * 0.92f) * opacity);
            return float4(emissive, outA);
        }
        float3 emissive = albedo.rgb * 0.65f;
        float lum = max(albedo.r, max(albedo.g, albedo.b));
        float outA = (albedo.a > 0.02f && albedo.a < 0.99f) ? albedo.a : lum;
        return float4(emissive, saturate(outA * opacity));
    }

    // Special forward-additive invisible/telepathic aura preview (e.g., dark.model: special\invisible + act34\act34_aura)
    if (alphaMode == 9) {
        if (shadingMode == 3) {
            return float4(finalColor, 0.72f);
        }
        float3 auraCore = albedo.rgb;
        if (glowOn > 0.5f) {
            float3 mip1 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 1.8f).rgb;
            float3 mip2 = TexAlbedo.SampleLevel(Sampler0, IN.uv, 3.2f).rgb;
            auraCore = saturate(albedo.rgb * 2.40f + mip1 * 0.95f + mip2 * 0.55f);
        } else {
            auraCore = saturate(albedo.rgb * 1.25f);
        }
        float auraLum = max(auraCore.r, max(auraCore.g, auraCore.b));
        // Dark ghostly Fresnel silhouette so the full Dark One figure is readable alongside its glowing nervous-system aura
        float3 ghostRim = float3(0.26f, 0.22f, 0.32f) * (0.30f + fresnel * 1.15f) + float3(0.32f, 0.14f, 0.08f) * fresnel;
        float3 outCol = saturate(lerp(ghostRim, auraCore, saturate(auraLum * 1.6f)) + auraCore * 0.45f);
        float outA = saturate(max(0.24f + fresnel * 0.52f, auraLum * 1.25f) * opacity);
        return float4(outCol, outA);
    }

    return float4(finalColor, isCutoutMesh ? cutoutOutAlpha : 1.0f);
}
