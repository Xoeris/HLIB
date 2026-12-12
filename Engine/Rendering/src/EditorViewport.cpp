// HRENDER editor viewport: background, grid + axes, lit meshes, selection wireframe and the orientation triad, drawn
// with HSL shaders through HLIB::Engine::RHI. Matches the legacy viewport's non-sky look (same colours, grid levels and fades,
// key + fill + hemisphere lighting) and uses its exact model / view / projection matrices, so picking and gizmos,
// which the legacy library still computes, line up with what is drawn.
#include "HRender/EditorViewport.h"

#include "HLIB/Engine/Core/Math.hpp"
#include "HLIB/Engine/RHI/RHI.hpp"
#include "HLIB/Engine/Shaders/Shaders.hpp"
#include "ModeOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

using HLIB::Engine::Core::Mat4;

namespace {

const char* kBackgroundHsl = R"(shader EditorBackground {
    properties { color Top; color Bottom; }
    attributes { float2 position; }
    varyings { float t; }
    vertex { vary.t = attr.position.y * 0.5 + 0.5; return float4(attr.position, 0.999, 1.0); }
    fragment { return float4(mix(Bottom.rgb, Top.rgb, smoothstep(0.35, 1.0, vary.t)), 1.0); }
})";

// grid, axes, selection wireframe, triad: one colour per draw; Fade > 0 fades like the legacy grid
const char* kLineHsl = R"(shader EditorLines {
    properties { float4x4 MVP; float4x4 Model; color Color; float3 Eye; float Fade; float Bias; }
    attributes { float3 position; }
    varyings { float3 world; }
    vertex {
        vary.world = (Model * float4(attr.position, 1.0)).xyz;
        var p = MVP * float4(attr.position, 1.0);
        p.z = p.z - Bias * p.w;   // lines lying on the ground: pulled toward the camera so they do not z-fight
        return p;
    }
    fragment {
        var a = Color.a;
        if (Fade > 0.0) {
            let d = length(vary.world - Eye);
            a = a * (1.0 - smoothstep(Fade * 0.12, Fade, d));
            a = a * smoothstep(0.0, 0.10, abs(Eye.y - vary.world.y) / max(d, 0.0001));
        }
        return float4(Color.rgb, a);
    }
})";

// physical sky + volumetric clouds + night sky + Blender-fitted ground gradient (port of viewport_sky.inc in HSL 1.1)
const char* kSkyHsl = R"(shader EditorSky {
    properties {
        float3 CamR; float3 CamU; float3 CamF;
        float TanHalf; float Aspect;
        float3 SunDir; float3 SunCol; float3 SkyUp; float3 SkyDown;
        float Exposure; float EyeAlt; float E; float Night; float SkyGain;
        float Time; float Coverage; float CloudDen; float CloudBottom; float CloudTop;
        float MoonOn; float MoonSize; float MoonGlow; float Stars; float MoonPhase; float3 MoonCol;
        float StormOn; float StormR; float StormEye; float StormSpin; float StormDark; float2 StormC;
        float4 Tornado; float4 TornadoAnim;
        texture3D Noise;
    }
    attributes { float2 position; }
    varyings { float2 uv; }

    const float Re = 6360.0;
    const float Ra = 6460.0;
    const float3 BR = float3(5.802e-3, 13.558e-3, 33.1e-3);
    const float BM = 3.996e-3;
    const float BMX = 4.40e-3;
    const float3 BO = float3(0.650e-3, 1.881e-3, 0.085e-3);
    const float PI = 3.14159265;

    fn raySphere(float3 ro, float3 rd, float r) -> float2 {
        let b = dot(ro, rd);
        let c = dot(ro, ro) - r * r;
        let d = b * b - c;
        if (d < 0.0) { return float2(1e9, -1e9); }
        let sd = sqrt(d);
        return float2(-b - sd, -b + sd);
    }

    fn extinction(float h) -> float3 {
        return BR * exp(-h / 8.0) + float3(BMX * exp(-h / 1.2)) + BO * max(0.0, 1.0 - abs(h - 25.0) / 15.0);
    }

    fn sunTransmittance(float3 p, float3 s) -> float3 {
        if (raySphere(p, s, Re).x > 0.0) { return float3(0.0); }
        let L = raySphere(p, s, Ra).y;
        let dt = L / 6.0;
        var od = float3(0.0);
        for i in 0..6 {
            let q = p + s * (dt * (float(i) + 0.5));
            od += extinction(length(q) - Re);
        }
        return exp(-od * dt);
    }

    fn hg(float mu, float g) -> float {
        let g2 = g * g;
        return (1.0 - g2) / (4.0 * PI * pow(1.0 + g2 - 2.0 * g * mu, 1.5));
    }

    fn atmosphere(float3 ro, float3 rd, float3 trueRd, float3 s, float maxT, out float3 Tview) -> float3 {
        let L = min(raySphere(ro, rd, Ra).y, maxT);
        let mu = dot(trueRd, s);
        let pr = 3.0 / (16.0 * PI) * (1.0 + mu * mu);
        let pm = hg(mu, 0.8);
        var T = float3(1.0);
        var acc = float3(0.0);
        var tPrev = 0.0;
        for i in 0..16 {
            let f = (float(i) + 1.0) / 16.0;
            let t1 = L * f * f;
            let dt = t1 - tPrev;
            let tm = tPrev + dt * 0.5;
            tPrev = t1;
            let q = ro + rd * tm;
            let h = max(length(q) - Re, 0.0);
            let e = extinction(h);
            let scat = BR * exp(-h / 8.0) * pr + float3(BM * exp(-h / 1.2) * pm);
            let stepT = exp(-e * dt);
            acc += T * sunTransmittance(q, s) * scat * (float3(1.0) - stepT) / max(e, float3(1e-7));
            T *= stepT;
        }
        Tview = T;
        return acc;
    }

    fn remap(float v, float a, float b, float c, float d) -> float {
        return c + (v - a) / (b - a) * (d - c);
    }

    fn stormMask(float3 q) -> float {
        if (StormOn < 0.5) { return 0.0; }
        let d = q.xz - StormC;
        let r = length(d);
        let rr = r / StormR;
        if (rr > 1.5) { return 0.0; }
        let arms = 0.5 + 0.5 * cos(3.0 * atan(d.y, d.x) + 9.0 * log(1.0 + rr * 2.5) - Time * StormSpin * 0.35);
        let body = smoothstep(1.3, 0.1, rr);
        return body * mix(0.65, 1.0, arms);
    }

    fn stormEye(float3 q) -> float {
        if (StormOn < 0.5 || StormEye < 0.01) { return 0.0; }
        return 1.0 - smoothstep(StormEye * 0.6, StormEye * 1.2, length(q.xz - StormC));
    }

    fn cloudDensity(float3 q, float h, bool lod) -> float {
        let hn = (h - CloudBottom) / (CloudTop - CloudBottom);
        if (hn <= 0.0 || hn >= 1.0) { return 0.0; }
        var p = q - float3(0.0, Re, 0.0) + float3(Time * 0.010, 0.0, Time * 0.004);
        if (TornadoAnim.w > 0.5) {
            let td = p.xz - Tornado.xz;
            let tr = length(td);
            if (tr < Tornado.y) {
                let tinfl = 1.0 - smoothstep(0.0, Tornado.y, tr);
                let rotAngle = (tinfl * tinfl * 7.5 + tinfl * 2.8) + TornadoAnim.x * (1.2 + 2.0 * tinfl);
                let cr = cos(rotAngle);
                let sr = sin(rotAngle);
                let swirled = float2(td.x * cr - td.y * sr, td.x * sr + td.y * cr);
                p.xz = Tornado.xz + mix(td, swirled, tinfl * 0.95);
            }
        }
        let uvw = p * float3(0.09, 0.2, 0.09);
        let n = sample(Noise, uvw).r;
        let weather = smoothstep(0.3, 0.75, sample(Noise, float3(uvw.x, 0.5, uvw.z) * 0.11 + float3(0.37, 0.0, 0.71)).r);
        var cov = clamp(Coverage * mix(0.35, 1.25, weather), 0.0, 1.0);
        let sm = stormMask(q);
        cov = clamp(mix(cov, 1.0, sm * 0.95) * (1.0 - stormEye(q)), 0.0, 1.0);
        let tDist = length(q.xz - Tornado.xz);
        var tInfl = 0.0;
        if (TornadoAnim.w > 0.5 && tDist < Tornado.y) {
            tInfl = (1.0 - smoothstep(0.0, Tornado.y, tDist)) * clamp(TornadoAnim.y, 0.0, 1.0);
            cov = clamp(mix(cov, 1.0, tInfl * 0.96), 0.0, 1.0);
        }
        var cell = clamp(remap(n, 1.0 - cov, 1.0, 0.0, 1.0), 0.0, 1.0);
        var top = mix(0.25, 1.0, cell);
        top = mix(top, 1.0, sm * 0.8);
        if (tInfl > 0.0) { top = mix(top, 1.0, tInfl * 0.88); }
        var prof = smoothstep(0.0, 0.06, hn) * (1.0 - smoothstep(top * 0.55, top, hn));
        if (tInfl > 0.0) {
            let d = q.xz - Tornado.xz;
            let normD = tDist / Tornado.y;
            let spiral = 0.5 + 0.5 * cos(3.0 * atan(d.y, d.x) + 7.5 * log(1.0 + normD * 3.5) - TornadoAnim.x * 2.8);
            let wallBase = tInfl * (1.0 - smoothstep(top * 0.7, top, hn));
            prof = max(prof, wallBase);
            cell = max(cell, tInfl * mix(0.75, 1.0, spiral));
        }
        let base = clamp(remap(cell * prof, 0.05, 1.0, 0.0, 1.0), 0.0, 1.0);
        if (lod || base <= 0.0) { return base; }
        var det = sample(Noise, uvw * 5.1 - float3(Time * 0.003, 0.0, 0.0)).g;
        det = mix(det, 1.0 - det, clamp(hn * 4.0, 0.0, 1.0));
        return clamp(remap(base, det * 0.35, 1.0, 0.0, 1.0), 0.0, 1.0);
    }

    fn ign(float2 px) -> float {
        return fract(52.9829189 * fract(dot(px, float2(0.06711056, 0.00583715))));
    }

    fn nHash(float3 p) -> float {
        return fract(sin(dot(p, float3(12.9898, 78.233, 37.719))) * 43758.5453);
    }

    fn nNoise(float3 p) -> float {
        let i = floor(p);
        var f = fract(p);
        f = f * f * (float3(3.0) - 2.0 * f);
        let a = mix(mix(nHash(i), nHash(i + float3(1.0, 0.0, 0.0)), f.x),
                    mix(nHash(i + float3(0.0, 1.0, 0.0)), nHash(i + float3(1.0, 1.0, 0.0)), f.x), f.y);
        let b = mix(mix(nHash(i + float3(0.0, 0.0, 1.0)), nHash(i + float3(1.0, 0.0, 1.0)), f.x),
                    mix(nHash(i + float3(0.0, 1.0, 1.0)), nHash(i + float3(1.0, 1.0, 1.0)), f.x), f.y);
        return mix(a, b, f.z);
    }

    fn nightSky(float3 rd, float3 s) -> float3 {
        let t = 1.0 - exp(-3.0 * max(rd.y, 0.0));
        var c = mix(float3(0.00040, 0.00050, 0.00070), float3(0.00004, 0.00005, 0.00012), t) * step(0.0001, Stars + MoonOn);
        let up = smoothstep(-0.02, 0.04, rd.y);
        let mwN = normalize(float3(0.35, 0.75, 0.55));
        let band = exp(-pow(dot(rd, mwN) * 5.0, 2.0));
        let dust = nNoise(rd * 9.0) * 0.6 + nNoise(rd * 23.0) * 0.4;
        c += float3(0.00035, 0.00042, 0.00065) * band * smoothstep(0.3, 0.85, dust) * up;
        for L in 0..3 {
            var grid = 95.0;
            var thr0 = 0.9993;
            var amp = 0.06;
            if (L == 0) { grid = 420.0; thr0 = 0.992; amp = 0.010; }
            else if (L == 1) { grid = 210.0; thr0 = 0.996; amp = 0.025; }
            let thr = 1.0 - (1.0 - thr0) * Stars;
            let p = rd * grid + float(L) * 17.3;
            let ip = floor(p);
            let f = fract(p);
            let h = nHash(ip);
            if (h > thr) {
                let j = float3(fract(h * 91.7), fract(h * 53.3), fract(h * 17.9));
                let d = length(f - (float3(0.25) + 0.5 * j));
                let mag = (h - thr) / (1.0 - thr);
                let tint = mix(float3(0.8, 0.88, 1.0), float3(1.0, 0.88, 0.7), fract(h * 7.1));
                c += tint * amp * (0.35 + mag) * smoothstep(0.22, 0.0, d) * up;
            }
        }
        let md = normalize(s);
        let cm = dot(rd, md);
        if (cm > 0.0 && MoonOn > 0.5) {
            c += MoonCol * 0.0011 * MoonGlow * exp(-(1.0 - cm) * 700.0 / max(MoonSize, 0.2)) * up;
            let MR = 0.013 * MoonSize;
            let mr = normalize(cross(md, float3(0.0, 1.0, 0.0)));
            let mu2 = cross(mr, md);
            let q = float2(dot(rd, mr), dot(rd, mu2)) / MR;
            let r2 = dot(q, q);
            if (r2 < 1.0) {
                let n = float3(q, sqrt(1.0 - r2));
                let lit = smoothstep(0.0, 0.22, dot(n, normalize(float3(sin(MoonPhase) * 0.97, sin(MoonPhase) * 0.22, cos(MoonPhase)))));
                let maria = smoothstep(0.35, 0.65, nNoise(float3(q * 2.6, 3.0)) * 0.65 + nNoise(float3(q * 7.0, 9.0)) * 0.35);
                let alb = mix(1.0, 0.62, maria);
                let edge = smoothstep(1.0, 0.94, r2);
                c = mix(c, mix(float3(1.0), MoonCol, 0.4) * 0.06 * alb * (0.012 + lit), edge);
            }
        }
        return c;
    }

    fn toneFwd(float3 xIn) -> float3 {
        var x = clamp((xIn * (2.51 * xIn + float3(0.03))) / (xIn * (2.43 * xIn + float3(0.59)) + float3(0.14)), float3(0.0), float3(1.0));
        x = x * x * (float3(3.0) - 2.0 * x) * 0.15 + x * 0.85;
        return pow(x, float3(1.0 / 2.2));
    }

    fn toneInv(float3 d) -> float3 {
        var lo = float3(0.0);
        var hi = float3(8.0);
        for i in 0..14 {
            let m = 0.5 * (lo + hi);
            let up = step(toneFwd(m), d);
            lo = mix(lo, m, up);
            hi = mix(m, hi, up);
        }
        return 0.5 * (lo + hi);
    }

    fn hzOut(float3 hdr, float2 px) -> float3 {
        var x = max(hdr * Exposure, float3(0.0));
        let bloom = max(x - float3(1.0), float3(0.0));
        x += bloom * 0.12;
        x = clamp((x * (2.51 * x + float3(0.03))) / (x * (2.43 * x + float3(0.59)) + float3(0.14)), float3(0.0), float3(1.0));
        x = x * x * (float3(3.0) - 2.0 * x) * 0.15 + x * 0.85;
        let dither = (fract(sin(dot(px, float2(12.9898, 78.233))) * 43758.5453) - 0.5) / 255.0;
        return pow(x, float3(1.0 / 2.2)) + float3(dither);
    }

    fn skyColor(float3 rd, float3 s, float2 px, out float3 outCL, out float outCT) -> float3 {
        outCL = float3(0.0);
        outCT = 1.0;
        let ro = float3(0.0, Re + EyeAlt, 0.0);
        let mu = dot(rd, s);
        if (rd.y < 0.0) {
            let th = degrees(asin(clamp(-rd.y, 0.0, 1.0)));
            let A = float3(53.5, 66.3, 82.3);
            let disp = (A + (float3(233.0) - A) * exp(-th / 7.25)) / 255.0;
            let groundHdr = toneInv(disp) / max(Exposure, 1e-4);
            var Tv = float3(1.0);
            let hdir = normalize(float3(rd.x, 0.0008, rd.z));
            let atLine = atmosphere(ro, hdir, hdir, s, 1e9, Tv) * E * SkyGain;
            return mix(atLine, groundHdr, smoothstep(0.0, 0.5, th));
        }
        let sB = raySphere(ro, rd, Re + CloudBottom);
        let sT = raySphere(ro, rd, Re + CloudTop);
        let t0 = sB.y;
        let t1 = min(sT.y, t0 + 80.0);
        var Tc = 1.0;
        var tFirst = -1.0;
        var cc = float3(0.0);
        if ((Coverage > 0.001 || StormOn > 0.5 || TornadoAnim.w > 0.5) && t1 > t0) {
            let dt = (t1 - t0) / 56.0;
            let jitter = ign(px);
            let ph1 = hg(mu, 0.8);
            let ph2 = hg(mu, -0.2);
            let sunAt = sunTransmittance(float3(0.0, Re + 3.0, 0.0), s) * E;
            let ambTop = SkyUp * 1.6;
            let ambBot = SkyUp * 0.6 + SkyDown * 0.8;
            let SIG = 60.0;
            for i in 0..56 {
                let t = t0 + dt * (float(i) + jitter);
                let q = ro + rd * t;
                let h = length(q) - Re;
                let d = cloudDensity(q, h, false) * CloudDen;
                if (d < 0.002) { continue; }
                if (tFirst < 0.0) { tFirst = t; }
                var od = 0.0;
                var stepL = 0.06;
                var lq = q;
                for j in 0..6 {
                    lq += s * stepL;
                    od += cloudDensity(lq, length(lq) - Re, j > 2) * stepL;
                    stepL *= 1.6;
                }
                od *= CloudDen * SIG * 0.35;
                var ms = 0.0;
                var a = 1.0;
                var b = 1.0;
                var c = 1.0;
                for k in 0..3 {
                    ms += a * exp(-od * b) * mix(ph2, ph1, 0.7 * c);
                    a *= 0.5;
                    b *= 0.25;
                    c *= 0.5;
                }
                let powder = 1.0 - exp(-d * SIG * 0.12);
                let hn = clamp((h - CloudBottom) / (CloudTop - CloudBottom), 0.0, 1.0);
                var S = sunAt * ms * mix(0.5, 1.0, powder) * 4.0 * PI * 0.4 + mix(ambBot, ambTop, hn);
                S *= 1.0 - clamp(stormMask(q) * 0.7 * StormDark, 0.0, 0.93);
                if (TornadoAnim.w > 0.5) {
                    let td = length(q.xz - Tornado.xz);
                    if (td < Tornado.y) {
                        let tinfl = 1.0 - smoothstep(0.0, Tornado.y, td);
                        S *= 1.0 - clamp(tinfl * 0.85 * TornadoAnim.z, 0.0, 0.92);
                    }
                }
                let st = exp(-d * SIG * dt);
                cc += Tc * S * (1.0 - st);
                Tc *= st;
                if (Tc < 0.01) { break; }
            }
        }
        outCL = cc;
        outCT = Tc;
        var Tv = float3(1.0);
        var far = atmosphere(ro, rd, rd, s, 1e9, Tv) * E;
        let disk = smoothstep(0.99994, 0.99997, mu);
        let corona = pow(max(mu, 0.0), 380.0) * 16.0 + pow(max(mu, 0.0), 40.0) * 2.8 + pow(max(mu, 0.0), 6.0) * 0.35;
        far += E * Tv * (float3(disk * 800.0) + SunCol * corona);
        far *= SkyGain;
        if (tFirst < 0.0 || Tc >= 0.999) { return far; }
        var Tn = float3(1.0);
        let near = atmosphere(ro, rd, rd, s, tFirst, Tn) * E * SkyGain;
        let edgeGlow = pow(max(mu, 0.0), 12.0) * smoothstep(0.02, 0.95, Tc) * (1.0 - Tc) * 1.8;
        let crepuscular = SunCol * edgeGlow * E;
        return near + Tn * cc + far * Tc + crepuscular;
    }

    vertex {
        vary.uv = attr.position * 0.5 + 0.5;
        return float4(attr.position, 0.999, 1.0);
    }
    fragment {
        let nd = vary.uv * 2.0 - 1.0;
        let rd = normalize(CamF + CamR * (nd.x * TanHalf * Aspect) + CamU * (nd.y * TanHalf));
        var gCL = float3(0.0);
        var gCT = 1.0;
        let px = frag_coord().xy;
        var col = skyColor(rd, SunDir, px, gCL, gCT);
        if (Night > 0.5) {
            col = nightSky(rd, SunDir) * gCT + gCL * float3(0.75, 0.85, 1.0);
        }
        return float4(hzOut(col, px), 1.0);
    }
})";

// sun shadow map (24-bit packed depth in RGBA8 so it works identically on Vulkan 1.0 and OpenGL ES 3.0)
const char* kShadowHsl = R"(shader EditorShadow {
    properties { float4x4 LightMVP; }
    attributes { float3 position; float3 normal; float2 uv; }
    varyings { float z; }
    vertex {
        let p = LightMVP * float4(attr.position, 1.0);
        vary.z = p.z / p.w * 0.5 + 0.5;
        return p;
    }
    fragment {
        let scaled = clamp(vary.z, 0.0, 1.0) * 16777215.0;
        let r = floor(scaled / 65536.0);
        let rem = scaled - r * 65536.0;
        let g = floor(rem / 256.0);
        let b = rem - g * 256.0;
        return float4(r / 255.0, g / 255.0, b / 255.0, 1.0);
    }
})";

// SSAO pre-pass: octahedral world normal in RG + 16-bit log-linear depth in BA
const char* kAoGeoHsl = R"(shader EditorAoGeo {
    properties { float4x4 MVP; float4x4 Model; float3 Eye; float3 CamF; float Near; float Far; }
    attributes { float3 position; float3 normal; float2 uv; }
    varyings { float3 normal; float3 world; }
    vertex {
        vary.normal = (Model * float4(attr.normal, 0.0)).xyz;
        vary.world = (Model * float4(attr.position, 1.0)).xyz;
        return MVP * float4(attr.position, 1.0);
    }
    fragment {
        var n = normalize(vary.normal);
        if (!front_facing()) { n = -n; }
        let denom = abs(n.x) + abs(n.y) + abs(n.z);
        var oct = n.xy / max(denom, 1e-5);
        if (n.z < 0.0) {
            let sx = 1.0 - abs(oct.y);
            let sy = 1.0 - abs(oct.x);
            var ox = sx; if (oct.x < 0.0) { ox = -sx; }
            var oy = sy; if (oct.y < 0.0) { oy = -sy; }
            oct = float2(ox, oy);
        }
        let rg = oct * 0.5 + 0.5;
        let linZ = max(dot(vary.world - Eye, CamF), Near);
        let logZ = clamp(log(linZ / Near) / log(Far / Near), 0.0, 0.9995);
        let d16 = logZ * 65535.0;
        let hi = floor(d16 / 256.0);
        let lo = d16 - hi * 256.0;
        return float4(rg.x, rg.y, hi / 255.0, lo / 255.0);
    }
})";

// SSAO pass: 16-sample cosine-weighted golden-angle hemisphere around world N (port of viewport_ao.inc)
const char* kAoHsl = R"(shader EditorAo {
    properties {
        float4x4 VP; float3 Eye; float3 CamR; float3 CamU; float3 CamF;
        float TanHalf; float Aspect; float Near; float Far; float Strength;
        texture2D Gbuf;
    }
    attributes { float2 position; }
    varyings { float2 uv; }

    fn decodeLogZ(float4 g) -> float {
        return (g.b * 255.0 * 256.0 + g.a * 255.0) / 65535.0;
    }

    fn decodeNormal(float2 rg) -> float3 {
        let f = rg * 2.0 - 1.0;
        var n = float3(f.x, f.y, 1.0 - abs(f.x) - abs(f.y));
        if (n.z < 0.0) {
            let sx = 1.0 - abs(n.y);
            let sy = 1.0 - abs(n.x);
            var ox = sx; if (n.x < 0.0) { ox = -sx; }
            var oy = sy; if (n.y < 0.0) { oy = -sy; }
            n.x = ox;
            n.y = oy;
        }
        return normalize(n);
    }

    fn ign(float2 p) -> float {
        return fract(52.9829189 * fract(dot(p, float2(0.06711056, 0.00583715))));
    }

    vertex {
        vary.uv = float2(attr.position.x * 0.5 + 0.5, 0.5 - attr.position.y * 0.5);
        return float4(attr.position, 0.0, 1.0);
    }
    fragment {
        let g = sample(Gbuf, vary.uv);
        let logZ = decodeLogZ(g);
        if (logZ >= 0.999) { return float4(1.0); }
        let logRatio = log(Far / Near);
        let lin = Near * exp(logZ * logRatio);
        let nd = float2(vary.uv.x * 2.0 - 1.0, 1.0 - vary.uv.y * 2.0);
        let ray = CamF + CamR * (nd.x * TanHalf * Aspect) + CamU * (nd.y * TanHalf);
        let P = Eye + ray * lin;
        let N = decodeNormal(g.rg);
        let R = clamp(lin * 0.06, 0.15, 6.0);
        var refUp = float3(0.0, 1.0, 0.0);
        if (abs(N.y) >= 0.99) { refUp = float3(1.0, 0.0, 0.0); }
        let T = normalize(cross(N, refUp));
        let B = cross(N, T);
        let rot = ign(frag_coord().xy) * 6.2831853;
        var occ = 0.0;
        for i in 0..16 {
            let fi = (float(i) + 0.5) / 16.0;
            let a = rot + float(i) * 2.399963;
            let r = sqrt(fi);
            let h = float3(cos(a) * r, sin(a) * r, sqrt(max(1.0 - fi, 0.0)));
            let sc = mix(0.1, 1.0, fi * fi);
            let Sp = P + (T * h.x + B * h.y + N * h.z) * (R * sc);
            let c = VP * float4(Sp, 1.0);
            if (c.w <= 0.0) { continue; }
            let suv = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5);
            if (suv.x < 0.0 || suv.y < 0.0 || suv.x > 1.0 || suv.y > 1.0) { continue; }
            let sg = sample(Gbuf, suv);
            let sLogZ = decodeLogZ(sg);
            if (sLogZ >= 0.999) { continue; }
            let sceneLin = Near * exp(sLogZ * logRatio);
            let sampLin = dot(Sp - Eye, CamF);
            let bias = 0.02 * R + 0.003 * lin;
            if (sampLin - sceneLin > bias) {
                occ += smoothstep(0.0, 1.0, R / max(abs(lin - sceneLin), 1e-3));
            }
        }
        let ao = clamp(1.0 - Strength * occ / 16.0, 0.0, 1.0);
        return float4(ao, ao, ao, 1.0);
    }
})";

// SSAO 5x5 depth-aware blur
const char* kAoBlurHsl = R"(shader EditorAoBlur {
    properties { float2 InvSize; float Near; float Far; texture2D RawAO; texture2D Gbuf; }
    attributes { float2 position; }
    varyings { float2 uv; }

    fn linZ(float4 g) -> float {
        let logZ = (g.b * 255.0 * 256.0 + g.a * 255.0) / 65535.0;
        return Near * exp(logZ * log(Far / Near));
    }

    vertex {
        vary.uv = float2(attr.position.x * 0.5 + 0.5, 0.5 - attr.position.y * 0.5);
        return float4(attr.position, 0.0, 1.0);
    }
    fragment {
        let c = linZ(sample(Gbuf, vary.uv));
        var sum = 0.0;
        var wsum = 0.0;
        for iy in 0..5 {
            for ix in 0..5 {
                let q = clamp(vary.uv + float2(float(ix - 2), float(iy - 2)) * InvSize, float2(0.0), float2(1.0));
                let l = linZ(sample(Gbuf, q));
                if (abs(l - c) < 0.04 * c + 0.02) {
                    sum += sample(RawAO, q).r;
                    wsum += 1.0;
                }
            }
        }
        var ao = 1.0;
        if (wsum > 0.0) { ao = sum / wsum; }
        return float4(ao, ao, ao, 1.0);
    }
})";

// mesh lighting: studio (non-sky) + physical Shaded "real" lighting (GGX sun, PCF shadow map, SSAO, sky ambient, fog, ACES)
const char* kMeshHsl = R"(shader EditorMesh {
    properties {
        float4x4 MVP; float4x4 Model; color Color; float3 LightDir; float3 Eye; float Lit; float Real;
        float3 SunDir; float3 SunCol; float3 SkyUp; float3 SkyDown;
        float3 FogCol; float3 FogSun; float Exposure;
        float4x4 LightVP; float ShadowBias; float ShadowTexel; float ShadowOn;
        float AOOn; float2 ViewportSize;
        texture2D AlbedoTex; texture2D ShadowMap; texture2D AOTex;
    }
    attributes { float3 position; float3 normal; float2 uv; }
    varyings { float3 normal; float3 world; float2 uv; }

    fn shadowTap(float2 uv, float cmpZ) -> float {
        let c = sample(ShadowMap, uv);
        let d = (c.r * 255.0 * 65536.0 + c.g * 255.0 * 256.0 + c.b * 255.0) / 16777215.0;
        if (cmpZ <= d) { return 1.0; }
        return 0.0;
    }

    fn shadowAt(float3 P, float3 N, float2 px) -> float {
        let cosTheta = clamp(dot(N, SunDir), 0.0, 1.0);
        let slopeBias = ShadowBias * (1.5 - cosTheta * 0.85);
        let c = LightVP * float4(P + N * slopeBias, 1.0);
        let q = float3(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5, c.z / c.w * 0.5 + 0.5);
        if (q.x <= 0.0 || q.x >= 1.0 || q.y <= 0.0 || q.y >= 1.0 || q.z >= 1.0) { return 1.0; }
        let rnd = fract(52.9829189 * fract(dot(px, float2(0.06711056, 0.00583715))));
        let phi = rnd * 6.2831853;
        let cp = cos(phi);
        let sp = sin(phi);
        let rotM = float2x2(cp, sp, -sp, cp);
        let innerRad = ShadowTexel * 0.85;
        let outerRad = ShadowTexel * (2.6 + clamp((1.0 - cosTheta) * 3.2, 0.0, 4.0));
        var sInner = 0.0;
        sInner += shadowTap(q.xy + rotM * float2(-0.7071, 0.7071) * innerRad, q.z - 0.0005);
        sInner += shadowTap(q.xy + rotM * float2(0.7071, 0.7071) * innerRad, q.z - 0.0005);
        sInner += shadowTap(q.xy + rotM * float2(-0.7071, -0.7071) * innerRad, q.z - 0.0005);
        sInner += shadowTap(q.xy + rotM * float2(0.7071, -0.7071) * innerRad, q.z - 0.0005);
        var sOuter = 0.0;
        sOuter += shadowTap(q.xy + rotM * float2(-0.95, 0.0) * outerRad, q.z - 0.0009);
        sOuter += shadowTap(q.xy + rotM * float2(0.95, 0.0) * outerRad, q.z - 0.0009);
        sOuter += shadowTap(q.xy + rotM * float2(0.0, -0.95) * outerRad, q.z - 0.0009);
        sOuter += shadowTap(q.xy + rotM * float2(0.0, 0.95) * outerRad, q.z - 0.0009);
        let s = sInner * 0.15 + sOuter * 0.10;
        let e = min(q.xy, float2(1.0) - q.xy);
        return mix(1.0, s, smoothstep(0.0, 0.06, min(e.x, e.y)));
    }

    fn hzOut(float3 hdr, float2 px) -> float3 {
        var x = max(hdr * Exposure, float3(0.0));
        let bloom = max(x - float3(1.0), float3(0.0));
        x += bloom * 0.12;
        x = clamp((x * (2.51 * x + float3(0.03))) / (x * (2.43 * x + float3(0.59)) + float3(0.14)), float3(0.0), float3(1.0));
        x = x * x * (float3(3.0) - 2.0 * x) * 0.15 + x * 0.85;
        let dither = (fract(sin(dot(px, float2(12.9898, 78.233))) * 43758.5453) - 0.5) / 255.0;
        return pow(x, float3(1.0 / 2.2)) + float3(dither);
    }

    vertex {
        vary.normal = (Model * float4(attr.normal, 0.0)).xyz;
        vary.world = (Model * float4(attr.position, 1.0)).xyz;
        vary.uv = attr.uv;
        return MVP * float4(attr.position, 1.0);
    }
    fragment {
        let baseCol = Color.rgb * sample(AlbedoTex, vary.uv).rgb;
        if (Lit < 0.5) { return float4(baseCol, Color.a); }
        var n = normalize(vary.normal);
        if (!front_facing()) { n = -n; }
        if (Real > 0.5) {
            let px = frag_coord().xy;
            let a = pow(max(baseCol, float3(0.0)), float3(2.2));
            let rough = 0.45;
            let F0 = float3(0.04);
            let V = normalize(Eye - vary.world);
            let L = SunDir;
            let ndl = max(dot(n, L), 0.0);
            let nv = max(dot(n, V), 1e-3);
            var sh = 1.0;
            if (ShadowOn > 0.5 && ndl > 0.0) { sh = shadowAt(vary.world, n, px); }
            let H = normalize(V + L);
            let nh = max(dot(n, H), 0.0);
            let al = rough * rough;
            let a2 = al * al;
            let dd = nh * nh * (a2 - 1.0) + 1.0;
            let D = a2 / (3.14159265 * dd * dd);
            let k = (rough + 1.0) * (rough + 1.0) / 8.0;
            let G = nv / (nv * (1.0 - k) + k) * ndl / (ndl * (1.0 - k) + k);
            let F = F0 + (float3(1.0) - F0) * pow(1.0 - max(dot(H, V), 0.0), 5.0);
            let kd = float3(1.0) - F;
            let hdl = max(dot(H, L), 0.0);
            let fd90 = 0.5 + 2.0 * rough * hdl * hdl;
            let lightScatter = 1.0 + (fd90 - 1.0) * pow(clamp(1.0 - ndl, 0.0, 1.0), 5.0);
            let viewScatter = 1.0 + (fd90 - 1.0) * pow(clamp(1.0 - nv, 0.0, 1.0), 5.0);
            let diffuseBRDF = kd * (a / 3.14159265) * lightScatter * viewScatter;
            let energyComp = float3(1.0) + F0 * (float3(1.0) / max(F, float3(0.05)) - float3(1.0)) * (rough * 0.45);
            let specularBRDF = (D * G * F / max(4.0 * nv * ndl, 1e-3)) * energyComp;
            let sssTerm = smoothstep(-0.25, 0.25, dot(n, L)) * 0.16;
            let rim = pow(clamp(1.0 - nv, 0.0, 1.0), 4.0) * max(dot(-V, L), 0.0);
            let direct = (diffuseBRDF + specularBRDF) * SunCol * ndl * sh + a * SunCol * (sssTerm * (1.0 - sh * 0.5) + rim * 0.45 * sh);
            var ambOcc = clamp(n.y * 0.25 + 0.75, 0.35, 1.0);
            if (AOOn > 0.5) { ambOcc *= sample(AOTex, px / ViewportSize).r; }
            let skyLight = mix(SkyDown, SkyUp, clamp(n.y * 0.5 + 0.5, 0.0, 1.0));
            let groundBounce = SkyDown * max(-n.y, 0.0) * 0.45;
            let amb = a * (skyLight + groundBounce) * ambOcc;
            let R = reflect(-V, n);
            let horizOcc = clamp(1.0 + dot(R, n) * 1.5, 0.0, 1.0);
            let Fv = F0 + (max(float3(1.0 - rough), F0) - F0) * pow(1.0 - nv, 5.0);
            let envSky = mix(SkyDown, SkyUp, clamp(R.y * 0.5 + 0.5, 0.0, 1.0));
            let env = envSky * Fv * mix(1.0, 0.35, rough) * ambOcc * horizOcc;
            let lit = direct + amb + env;
            let dv = vary.world - Eye;
            let dist = length(dv);
            let vdir = dv / max(dist, 1e-4);
            let fogDen = 1.0 / 14000.0;
            let fogF = 1.0 - exp(-dist * fogDen);
            var fogged = mix(lit, FogCol + FogSun * pow(max(dot(vdir, SunDir), 0.0), 8.0), fogF);
            if (dist > 0.6) {
                let toSun = max(dot(vdir, SunDir), 0.0);
                let mie = pow(toSun, 16.0) * 0.95 + pow(toSun, 4.0) * 0.28;
                let atten = 1.0 - exp(-dist * fogDen * 5.0);
                fogged += SunCol * mie * atten * 1.1;
            }
            return float4(hzOut(fogged, px), Color.a);
        }
        let key = max(dot(n, LightDir), 0.0);
        let fill = max(dot(n, normalize(Eye - vary.world)), 0.0);
        let hemi = mix(float3(0.42, 0.40, 0.37), float3(0.78, 0.80, 0.84), n.y * 0.5 + 0.5);
        let c = baseCol * (hemi * 0.7 + float3(1.0, 0.97, 0.9) * key * 0.7 + float3(fill * 0.45));
        return float4(c, Color.a);
    }
})";

// light / sky icons: screen-facing textured quads tinted like the legacy icons (32 px at any distance)
const char* kIconHsl = R"(shader EditorIcon {
    properties { float4x4 MVP; color Tint; texture2D Icon; }
    attributes { float3 position; float2 uv; }
    varyings { float2 uv; }
    vertex { vary.uv = attr.uv; return MVP * float4(attr.position, 1.0); }
    fragment {
        let t = sample(Icon, vary.uv);
        let a = t.a * Tint.a;
        if (a < 0.01) { discard; }
        return float4(Tint.rgb * t.rgb, a);
    }
})";

// particles, rain streaks and snow flakes (falloffs of the legacy particle and weather shaders)
const char* kSpriteHsl = R"(shader EditorSprite {
    properties { float4x4 MVP; float Shape; float Add; }
    attributes { float3 position; float2 corner; float4 tint; }
    varyings { float2 corner; float4 tint; }
    vertex { vary.corner = attr.corner; vary.tint = attr.tint; return MVP * float4(attr.position, 1.0); }
    fragment {
        let r = length(vary.corner);
        var col = vary.tint.rgb;
        var a = vary.tint.a;
        if (Shape > 6.5) {  // water droplet: a lit bead with a bright rim and a sun glint
            let q = r * r;
            if (q > 1.0) { discard; }
            let z = sqrt(1.0 - q);
            let rim = pow(1.0 - z, 2.0);
            let spec = pow(max(dot(normalize(float3(vary.corner.x, vary.corner.y, z)), normalize(float3(-0.4, 0.5, 0.8))), 0.0), 24.0);
            col = col * (0.35 + 0.5 * z) + float3(0.8, 0.9, 1.0) * (rim * 0.6) + float3(spec * 1.2);
            a = a * (0.55 + 0.45 * rim + spec);
        } else if (Shape > 4.5) {  // VFX particle (5) and streak (6); additive ones add colour * alpha, which may exceed 1
            let q = r * r;
            if (q > 1.0) { discard; }
            var g = exp(-q * 4.0) * (1.0 - q);
            if (Shape > 5.5) { g = exp(-vary.corner.x * vary.corner.x * 4.0); }
            if (Add > 0.5) { col = col * (a * g); a = 1.0; } else { a = a * g; }
        } else if (Shape > 3.5) {
            let q = r * r;
            if (q > 1.0) { discard; }
            a = a * exp(-q * 5.0) * (1.0 - q);
        } else if (Shape > 2.5) {
            a = a * exp(-vary.corner.x * vary.corner.x * vary.corner.y);
        } else if (Shape > 1.5) {
            if (r > 1.0) { discard; }
            col = mix(col, float3(0.5, 0.58, 0.76), smoothstep(0.45, 1.0, r));
            a = a * (1.0 - smoothstep(0.75, 1.0, r));
        } else if (Shape > 0.5) {
            a = a * max(1.0 - vary.corner.x * vary.corner.x, 0.0);
        } else {
            if (r > 1.0) { discard; }
            a = a * (1.0 - smoothstep(0.25, 1.0, r));
        }
        return float4(col, a);
    }
})";

// weather fog: exponential height fog with drifting banks and forward scattering (port of the legacy fog shader); the
// scene depth is the SSAO pre-pass
// shortcut: single-sample depth of the meshes only (slight edges against MSAA colour), upgrade to a resolved depth
const char* kFogHsl = R"(shader EditorFog {
    properties {
        float3 Eye; float3 CamR; float3 CamU; float3 CamF; float3 Sun; float3 Amb; float2 WindDir;
        float TanHalf; float Aspect; float Near; float Far; float FogFar;
        float Density; float Height; float Noise; float Time; float Wind; float SunI; float Scatter;
        texture2D Gbuf;
    }
    attributes { float2 position; }
    varyings { float2 ndc; }
    fn wxh(float n) -> float { return fract(sin(n * 12.9898) * 43758.5453); }
    fn n3(float3 p) -> float {
        let i = floor(p);
        var f = fract(p);
        f = f * f * (float3(3.0) - 2.0 * f);
        let n = i.x + i.y * 57.0 + i.z * 113.0;
        return mix(mix(mix(wxh(n), wxh(n + 1.0), f.x), mix(wxh(n + 57.0), wxh(n + 58.0), f.x), f.y),
                   mix(mix(wxh(n + 113.0), wxh(n + 114.0), f.x), mix(wxh(n + 170.0), wxh(n + 171.0), f.x), f.y), f.z);
    }
    fn wisp(float3 p) -> float {
        let q = p - float3(WindDir.x, 0.0, WindDir.y) * (Wind * Time);
        let w = 0.62 * n3(q * 0.035) + 0.38 * n3(q * 0.11 + float3(0.0, Time * 0.04, 0.0));
        return mix(1.0, 0.7 + 0.6 * smoothstep(0.2, 0.8, w), Noise);
    }
    vertex { vary.ndc = attr.position; return float4(attr.position, 0.0, 1.0); }
    fragment {
        let rd = normalize(CamF + CamR * (vary.ndc.x * TanHalf * Aspect) + CamU * (vary.ndc.y * TanHalf));
        let g = sample(Gbuf, float2(vary.ndc.x * 0.5 + 0.5, 0.5 - vary.ndc.y * 0.5));
        let logZ = (g.b * 255.0 * 256.0 + g.a * 255.0) / 65535.0;
        var D = FogFar;
        if (logZ < 0.999) { D = min(Near * exp(logZ * log(Far / Near)) / max(dot(rd, CamF), 1e-3), FogFar); }
        let H = max(Height, 0.1);
        let base = exp(-max(Eye.y, 0.0) / H);
        var integ = base * D;
        if (abs(rd.y) >= 1e-4) { integ = base * H / rd.y * (1.0 - exp(-rd.y * D / H)); }
        let jit = wxh(dot(frag_coord().xy, float2(0.0731, 1.713)) + fract(Time) * 3.7);
        let span = min(D, 160.0);
        var acc = 0.0;
        for i in 0..6 { acc += wisp(Eye + rd * (span * (float(i) + jit) / 6.0)); }
        let tau = Density * integ * mix(1.0, acc / 6.0, clamp(160.0 / max(D, 1.0), 0.35, 1.0));
        let a = 1.0 - exp(-tau);
        let mu = dot(rd, Sun);
        let k = 0.7;
        let hg = (1.0 - k * k) / (12.566 * pow(max(1.0 + k * k - 2.0 * k * mu, 1e-3), 1.5));
        let col = Amb + float3(1.0, 0.9, 0.75) * (hg * Scatter * min(SunI, 1.5) * 1.6 * max(Sun.y + 0.1, 0.0));
        return float4(col, a);
    }
})";

// std140 offsets come from reflection; this writes a property by name
struct Block {
    std::vector<uint8_t> data;
    const HLIB::Engine::Shaders::Reflection* refl = nullptr;
    void Init(const HLIB::Engine::Shaders::Reflection& r) { refl = &r; data.assign(r.propertyBlockSize, 0); }
    void Set(const char* name, const float* v, int n) {
        for (auto& p : refl->properties) {
            if (p.name != name) continue;
            if (HLIB::Engine::Shaders::ComponentCount(p.type) == 16) {  // mat4: four 16-byte columns, only from a full matrix
                if (n == 16) std::memcpy(data.data() + p.offset, v, 64);
            } else {
                std::memcpy(data.data() + p.offset, v, (size_t)std::min(n, HLIB::Engine::Shaders::ComponentCount(p.type)) * 4);
            }
            return;
        }
    }
    void Set(const char* name, float v) { Set(name, &v, 1); }
    void Set(const char* name, const Mat4& m) { Set(name, m.m.data(), 16); }
};

struct Shader {
    HLIB::Engine::Shaders::Reflection refl;
    HLIB::Engine::RHI::PipelineHandle pipeline;
};

struct MeshCache {
    HLIB::Engine::RHI::BufferHandle buffer;
    uint32_t vertices = 0;
    float rev = -1, floats = -1;
    std::vector<float> lines;  // triangle edges in local space (selection wireframe), built on demand
    HLIB::Engine::RHI::BufferHandle lineBuffer;
    HLIB::Engine::RHI::TextureHandle albedoTex;
    float texRev = 0;
};

}  // namespace

struct HR_Viewport {
    HR_SceneSource src{};
    std::unique_ptr<HLIB::Engine::RHI::Device> device;
    std::string error, deviceName;
    Shader background, skyShader, shadowShader, aoGeoShader, aoShader, aoBlurShader, lines, linesOverlay, mesh, meshBlend, flat, flatBlend, flatOverlay, spriteBlend, spriteAdd, spriteOver, fogShader, icon;
    ModeOverlayFn modeOverlay = nullptr;
    HLIB::Engine::RHI::TextureHandle skyNoise, whiteTex;
    bool skyNoiseReady = false;
    HLIB::Engine::RHI::RenderTargetHandle shadowTarget, aoGbuf, aoRaw, aoBlur;
    int aoW = 0, aoH = 0;
    HLIB::Engine::RHI::RenderTargetHandle fogDepthTarget;  // full-resolution depth for the weather fog
    int fogW = 0, fogH = 0;
    static constexpr uint32_t kShadowSize = 2048;
    std::vector<HLIB::Engine::RHI::BufferHandle> scratch;  // per-frame buffers (overlays, icon quads), destroyed at the next frame
    struct IconTex { HLIB::Engine::RHI::TextureHandle tex; bool ok = false; };
    std::map<int, IconTex> icons;
    float iconRev = -1;
    HLIB::Engine::RHI::BufferHandle bgTriangle, grid, axisX, axisZ;
    uint32_t gridVerts = 0;
    HLIB::Engine::RHI::RenderTargetHandle target;
    int width = 0, height = 0;
    std::map<std::string, MeshCache> meshes;

    bool Fail(const std::string& e) { error = e; return false; }

    bool MakeShader(const char* src_, Shader& out, HLIB::Engine::RHI::Topology topo, bool depthTest, bool depthWrite, bool blend, bool sampledTarget = false, bool additive = false) {
        HLIB::Engine::Shaders::CompileOptions opt;
        opt.spirv = device->Info().backend == HLIB::Engine::RHI::Backend::Vulkan;
        auto cs = HLIB::Engine::Shaders::Compile(src_, opt);
        if (!cs.ok) return Fail("HSL: " + cs.DiagnosticsText());
        HLIB::Engine::RHI::PipelineDesc pd;
        pd.spirvVertex = cs.spirvVertex;
        pd.spirvFragment = cs.spirvFragment;
        pd.glslesVertex = cs.glslVertex;
        pd.glslesFragment = cs.glslFragment;
        uint32_t off = 0;
        for (auto& a : cs.reflection.attributes) {
            uint32_t n = (uint32_t)HLIB::Engine::Shaders::ComponentCount(a.type);
            pd.attributes.push_back({a.location, n, off});
            off += n * 4;
        }
        pd.vertexStride = cs.reflection.vertexStride;
        pd.uniformBlockSize = cs.reflection.propertyBlockSize;
        for (auto& p : cs.reflection.properties)
            if (HLIB::Engine::Shaders::IsTexture(p.type)) pd.textureNames.push_back(p.glslName);  // binding order
        pd.topology = topo;
        pd.depthTest = depthTest;
        pd.depthWrite = depthWrite;
        pd.alphaBlend = blend;
        pd.additive = additive;
        pd.sampledTarget = sampledTarget;
        auto p = device->CreatePipeline(pd);
        if (!p) return Fail(p.Err().ToString());
        out.refl = cs.reflection;
        out.pipeline = p.Value();
        return true;
    }

    HLIB::Engine::RHI::BufferHandle Buffer(const std::vector<float>& v) {
        auto b = device->CreateVertexBuffer(v.data(), v.size() * sizeof(float));
        return b ? b.Value() : HLIB::Engine::RHI::BufferHandle{};
    }

    bool Init(const HR_SceneSource& s) {
        src = s;
        // Vulkan only inside HENGINECore: the legacy library keeps an OpenGL context current on the same thread, and a
        // second GL context there would break it.
        HLIB::Engine::RHI::DeviceOptions devOpt;
        devOpt.msaaSamples = 4;  // the legacy viewport renders with 4x MSAA
        auto dev = HLIB::Engine::RHI::CreateDevice(HLIB::Engine::RHI::Backend::Vulkan, devOpt);
        if (!dev) return Fail(dev.Err().ToString());
        device = std::move(dev.Value());
        deviceName = device->Info().deviceName;
        if (!MakeShader(kBackgroundHsl, background, HLIB::Engine::RHI::Topology::Triangles, false, false, false)) return false;
        if (!MakeShader(kSkyHsl, skyShader, HLIB::Engine::RHI::Topology::Triangles, false, false, false)) return false;
        if (!MakeShader(kShadowHsl, shadowShader, HLIB::Engine::RHI::Topology::Triangles, true, true, false, true)) return false;
        if (!MakeShader(kAoGeoHsl, aoGeoShader, HLIB::Engine::RHI::Topology::Triangles, true, true, false, true)) return false;
        if (!MakeShader(kAoHsl, aoShader, HLIB::Engine::RHI::Topology::Triangles, false, false, false, true)) return false;
        if (!MakeShader(kAoBlurHsl, aoBlurShader, HLIB::Engine::RHI::Topology::Triangles, false, false, false, true)) return false;
        if (!MakeShader(kLineHsl, lines, HLIB::Engine::RHI::Topology::Lines, true, false, true)) return false;
        if (!MakeShader(kLineHsl, linesOverlay, HLIB::Engine::RHI::Topology::Lines, false, false, true)) return false;
        if (!MakeShader(kMeshHsl, mesh, HLIB::Engine::RHI::Topology::Triangles, true, true, false)) return false;
        if (!MakeShader(kMeshHsl, meshBlend, HLIB::Engine::RHI::Topology::Triangles, true, false, true)) return false;
        if (!MakeShader(kLineHsl, flat, HLIB::Engine::RHI::Topology::Triangles, true, true, true)) return false;
        if (!MakeShader(kLineHsl, flatBlend, HLIB::Engine::RHI::Topology::Triangles, true, false, true)) return false;
        if (!MakeShader(kLineHsl, flatOverlay, HLIB::Engine::RHI::Topology::Triangles, false, false, true)) return false;
        if (!MakeShader(kSpriteHsl, spriteBlend, HLIB::Engine::RHI::Topology::Triangles, true, false, true)) return false;
        if (!MakeShader(kSpriteHsl, spriteAdd, HLIB::Engine::RHI::Topology::Triangles, true, false, true, false, true)) return false;
        if (!MakeShader(kSpriteHsl, spriteOver, HLIB::Engine::RHI::Topology::Triangles, false, false, true, false, true)) return false;
        if (!MakeShader(kFogHsl, fogShader, HLIB::Engine::RHI::Topology::Triangles, false, false, true)) return false;
        if (!MakeShader(kIconHsl, icon, HLIB::Engine::RHI::Topology::Triangles, false, false, true)) return false;
        const uint8_t dummyVox[4] = {0, 0, 0, 255};
        auto dn = device->CreateTexture3D({1, 1, 1, HLIB::Engine::RHI::Filter::Linear, HLIB::Engine::RHI::AddressMode::Repeat}, dummyVox);
        if (!dn) return Fail(dn.Err().ToString());
        skyNoise = dn.Value();
        const uint8_t whitePx[4] = {255, 255, 255, 255};
        auto wt = device->CreateTexture2D({1, 1, HLIB::Engine::RHI::Filter::Nearest, HLIB::Engine::RHI::AddressMode::ClampToEdge}, whitePx);
        if (!wt) return Fail(wt.Err().ToString());
        whiteTex = wt.Value();
        auto st = device->CreateSampledTarget(kShadowSize, kShadowSize, HLIB::Engine::RHI::Filter::Nearest);
        if (!st) return Fail(st.Err().ToString());
        shadowTarget = st.Value();
        bgTriangle = Buffer({-1, -1, 3, -1, -1, 3});
        // legacy grid: 1-unit lines over 100 x 100 on the ground plane, the axes drawn separately
        std::vector<float> g;
        const int N = 50;
        for (int i = -N; i <= N; ++i) {
            if (i == 0) continue;
            float a[] = {(float)i, 0, (float)-N, (float)i, 0, (float)N, (float)-N, 0, (float)i, (float)N, 0, (float)i};
            g.insert(g.end(), a, a + 12);
        }
        gridVerts = (uint32_t)(g.size() / 3);
        grid = Buffer(g);
        axisX = Buffer({-1, 0, 0, 1, 0, 0});  // scaled to the far clip per frame
        axisZ = Buffer({0, 0, -1, 0, 0, 1});
        return true;
    }

    // Upload changed meshes; returns the ids drawn this frame in the legacy order.
    void SyncMeshes(std::vector<std::pair<std::string, std::vector<float>>>& out) {
        // st[0..23] GetEntityState, st[24..39] GetEntityExtra
        std::set<std::string> seen;
        int n = src.GetEntityCount();
        char id[256];
        std::vector<float> data;
        for (int i = 0; i < n; ++i) {
            if (!src.GetEntityId(i, id, sizeof id)) continue;
            std::vector<float> st(40, 0.0f);
            if (!src.GetEntityState(id, st.data())) continue;
            src.GetEntityExtra(id, st.data() + 24);
            seen.insert(id);
            MeshCache& m = meshes[id];
            if (m.rev != st[21] || m.floats != st[22]) {
                int count = (int)st[22];
                if (m.buffer) { device->Destroy(m.buffer); m.buffer = {}; }
                if (m.lineBuffer) { device->Destroy(m.lineBuffer); m.lineBuffer = {}; }
                m.lines.clear();
                m.vertices = 0;
                if (count >= 24) {
                    data.resize((size_t)count);
                    if (src.GetEntityDrawData(id, data.data(), count) == count) {
                        m.buffer = Buffer(data);
                        m.vertices = (uint32_t)(count / 8);
                        // triangle edges for the selection wireframe
                        for (uint32_t t = 0; t + 2 < m.vertices; t += 3)
                            for (int e = 0; e < 3; ++e)
                                for (int k : {e, (e + 1) % 3}) {
                                    const float* v = &data[(size_t)(t + k) * 8];
                                    m.lines.insert(m.lines.end(), {v[0], v[1], v[2]});
                                }
                    }
                }
                m.rev = st[21];
                m.floats = st[22];
            }
            if (m.texRev != st[39]) {
                if (m.albedoTex) { device->Destroy(m.albedoTex); m.albedoTex = {}; }
                if (st[39] != 0.0f) {
                    int tw = 0, th = 0;
                    unsigned int trev = 0;
                    int tb = src.GetEntityTexture(id, 0, nullptr, 0, &tw, &th, &trev);
                    if (tb > 0 && tb == tw * th * 4) {
                        std::vector<uint8_t> px((size_t)tb);
                        if (src.GetEntityTexture(id, 0, px.data(), tb, &tw, &th, &trev) == tb) {
                            auto t = device->CreateTexture2D({(uint32_t)tw, (uint32_t)th, HLIB::Engine::RHI::Filter::Linear, HLIB::Engine::RHI::AddressMode::Repeat}, px.data());
                            if (t) m.albedoTex = t.Value();
                        }
                    }
                }
                m.texRev = st[39];
            }
            out.emplace_back(id, std::move(st));
        }
        for (auto it = meshes.begin(); it != meshes.end();) {
            if (seen.count(it->first)) { ++it; continue; }
            if (it->second.buffer) device->Destroy(it->second.buffer);
            if (it->second.lineBuffer) device->Destroy(it->second.lineBuffer);
            if (it->second.albedoTex) device->Destroy(it->second.albedoTex);
            it = meshes.erase(it);
        }
    }

    HLIB::Engine::RHI::DrawCall Draw(const Shader& s, HLIB::Engine::RHI::BufferHandle b, uint32_t verts, const Block& blk) {
        HLIB::Engine::RHI::DrawCall d;
        d.pipeline = s.pipeline;
        d.vertices = b;
        d.vertexCount = verts;
        d.uniforms = blk.data;
        return d;
    }

    // ── overlays: cameras, lights, icons, selection, gizmo, 3D cursor (legacy order, colours and sizes) ──
    struct LineBatch { uint32_t first, count; float color[4]; float width; bool depth; };

    void Overlays(HLIB::Engine::RHI::Pass& pass, const std::vector<std::pair<std::string, std::vector<float>>>& ents, const Mat4& VP, const Mat4& V,
                  const float eyeA[3]) {
        using HLIB::Engine::Core::Vec3;
        Vec3 eye{eyeA[0], eyeA[1], eyeA[2]};
        Vec3 camR{V.m[0], V.m[4], V.m[8]}, camU{V.m[1], V.m[5], V.m[9]}, camF{-V.m[2], -V.m[6], -V.m[10]};
        float ov[24];
        src.GetOverlayState(ov);
        std::vector<float> verts;
        std::vector<LineBatch> batches;
        auto add = [&](const std::vector<Vec3>& segs, std::initializer_list<float> col, float width, bool depth) {
            if (segs.empty()) return;
            LineBatch b{(uint32_t)(verts.size() / 3), (uint32_t)segs.size(), {}, width, depth};
            std::copy(col.begin(), col.end(), b.color);
            for (const Vec3& v : segs) verts.insert(verts.end(), {v.x, v.y, v.z});
            batches.push_back(b);
        };
        std::vector<float> triVerts;  // active camera's filled up-triangle(s)
        float triCol[4] = {0, 0, 0, 1};

        char selBuf[1024] = {};
        src.GetSelection(selBuf, sizeof selBuf);
        std::string active(selBuf, strcspn(selBuf, "\n"));

        for (const auto& [id, st] : ents) {
            int flags = (int)st[20];
            if (flags & 1) continue;
            Mat4 M;
            std::memcpy(M.m.data(), st.data(), 64);
            bool sel = active == id;
            // camera: frustum to its frame + the up triangle (filled on the active camera)
            if (flags & 2) {
                float hw = st[26], hh = st[27], d = st[28];
                Vec3 apex = M.TransformPoint({0, 0, 0});
                Vec3 c[4] = {M.TransformPoint({-hw, -hh, -d}), M.TransformPoint({hw, -hh, -d}), M.TransformPoint({hw, hh, -d}), M.TransformPoint({-hw, hh, -d})};
                std::vector<Vec3> segs;
                for (int i = 0; i < 4; ++i) { segs.push_back(apex); segs.push_back(c[i]); segs.push_back(c[i]); segs.push_back(c[(i + 1) % 4]); }
                float ty = hh * 1.15f, tw = hw * 0.6f, th = hw * 0.5f;
                Vec3 t0 = M.TransformPoint({-tw, ty, -d}), t1 = M.TransformPoint({tw, ty, -d}), t2 = M.TransformPoint({0, ty + th, -d});
                std::initializer_list<float> col = {sel ? 1.0f : 0.02f, sel ? 0.62f : 0.02f, sel ? 0.12f : 0.03f, 1.0f};
                if (st[29] != 0) {
                    for (const Vec3& v : {t0, t1, t2}) triVerts.insert(triVerts.end(), {v.x, v.y, v.z});
                    std::copy(col.begin(), col.end(), triCol);
                } else {
                    for (const Vec3& v : {t0, t1, t1, t2, t2, t0}) segs.push_back(v);
                }
                add(segs, col, sel ? 2.0f : 1.5f, true);
                continue;
            }
            // light shapes: spot cone, sun ray, area square, point drop line (not for icon-hidden lights)
            int lightType = (int)st[23];
            if (lightType && !(flags & 16)) {
                Vec3 p{M.m[12], M.m[13], M.m[14]};
                Vec3 f{st[33], st[34], st[35]}, r{st[36], st[37], st[38]};
                Vec3 u = HLIB::Engine::Core::Cross(f * -1.0f, r);
                std::vector<Vec3> segs;
                auto seg = [&](Vec3 a, Vec3 b) { segs.push_back(a); segs.push_back(b); };
                if (lightType == 2) {
                    float L = 1.5f, rad = L * std::tan(std::clamp(st[30], 1.0f, 179.0f) * 0.5f * 3.14159265f / 180.0f);
                    Vec3 prev;
                    for (int i = 0; i <= 24; ++i) {
                        float a = i / 24.0f * 2 * 3.14159265f;
                        Vec3 q = p + f * L + r * (rad * std::cos(a)) + u * (rad * std::sin(a));
                        if (i) seg(prev, q);
                        if (i % 6 == 0 && i < 24) seg(p, q);
                        prev = q;
                    }
                } else if (lightType == 3) {
                    seg(p, p + f * 2.0f);
                    seg(p + f * 2.0f, p + f * 1.8f + r * 0.1f);
                    seg(p + f * 2.0f, p + f * 1.8f - r * 0.1f);
                } else if (lightType == 4) {
                    float hsz = std::max(st[31], 0.05f);
                    Vec3 c4[4] = {p + (r + u) * hsz, p + (r - u) * hsz, p - (r + u) * hsz, p - (r - u) * hsz};
                    for (int i = 0; i < 4; ++i) seg(c4[i], c4[(i + 1) % 4]);
                    seg(p, p + f * 0.6f);
                } else {
                    seg(p, {p.x, 0, p.z});
                }
                add(segs, {sel ? 1.0f : 0.05f, sel ? 0.62f : 0.05f, sel ? 0.12f : 0.06f, 0.9f}, 1.0f, true);
            }
        }

        // other selected meshes, then the active one (triangle edges), as in the legacy viewport
        auto outline = [&](const std::string& id, const std::vector<float>& st, std::initializer_list<float> col) {
            if ((int)st[20] & (1 | 2 | 4)) return;
            MeshCache& m = meshes[id];
            if (m.lines.empty()) return;
            Mat4 M;
            std::memcpy(M.m.data(), st.data(), 64);
            std::vector<Vec3> segs;
            segs.reserve(m.lines.size() / 3);
            for (size_t i = 0; i + 2 < m.lines.size(); i += 3) {
                Vec3 w = M.TransformPoint({m.lines[i], m.lines[i + 1], m.lines[i + 2]});
                segs.push_back(w + HLIB::Engine::Core::Normalize(eye - w) * (0.002f * HLIB::Engine::Core::Length(eye - w)));  // pulled toward the eye
            }
            add(segs, col, 1.0f, true);
        };
        for (const auto& [id, st] : ents)
            if (st[32] == 2) outline(id, st, {0.85f, 0.42f, 0.08f, 0.5f});
        for (const auto& [id, st] : ents)
            if (st[32] == 1) outline(id, st, {1.0f, 0.69f, 0.13f, 0.55f});

        // transform gizmo: world-axis handles from the pivot, on top
        if (ov[5] != 0) {
            Vec3 g{ov[2], ov[3], ov[4]};
            float len = std::max(0.9f, 0.18f * HLIB::Engine::Core::Length(eye - g));
            const float cols[3][3] = {{0.95f, 0.25f, 0.25f}, {0.35f, 0.9f, 0.35f}, {0.3f, 0.5f, 1.0f}};
            for (int a = 0; a < 3; ++a) {
                Vec3 e2 = g + Vec3{(float)(a == 0), (float)(a == 1), (float)(a == 2)} * len;
                bool hot = (int)ov[1] == a;
                add({g, e2}, {hot ? 1.0f : cols[a][0], hot ? 0.85f : cols[a][1], hot ? 0.1f : cols[a][2], 1.0f}, 3.0f, false);
            }
        }
        // 3D cursor: crosshairs and a view-facing ring
        if (ov[9] != 0) {
            Vec3 c{ov[6], ov[7], ov[8]};
            float cr = std::max(0.15f, 0.03f * HLIB::Engine::Core::Length(eye - c));
            add({c - Vec3{cr * 1.5f, 0, 0}, c + Vec3{cr * 1.5f, 0, 0}}, {1.0f, 0.2f, 0.2f, 0.9f}, 1.5f, false);
            add({c - Vec3{0, cr * 1.5f, 0}, c + Vec3{0, cr * 1.5f, 0}}, {0.2f, 1.0f, 0.2f, 0.9f}, 1.5f, false);
            add({c - Vec3{0, 0, cr * 1.5f}, c + Vec3{0, 0, cr * 1.5f}}, {0.2f, 0.4f, 1.0f, 0.9f}, 1.5f, false);
            std::vector<Vec3> ring;
            for (int i = 0; i < 24; ++i)
                for (int k : {i, i + 1}) {
                    float a = (float)k * 2.0f * 3.14159265f / 24;
                    ring.push_back(c + camR * (std::cos(a) * cr) + camU * (std::sin(a) * cr));
                }
            add(ring, {0.9f, 0.9f, 0.9f, 0.85f}, 1.5f, false);
        }

        Mat4 I;
        if (!triVerts.empty()) {
            HLIB::Engine::RHI::BufferHandle tb = Buffer(triVerts);
            scratch.push_back(tb);
            Block fb;
            fb.Init(flat.refl);
            fb.Set("MVP", VP);
            fb.Set("Model", I);
            fb.Set("Color", triCol, 4);
            pass.draws.push_back(Draw(flat, tb, (uint32_t)(triVerts.size() / 3), fb));
        }
        if (!verts.empty()) {
            HLIB::Engine::RHI::BufferHandle lb = Buffer(verts);
            scratch.push_back(lb);
            for (const LineBatch& b : batches) {
                Block lbk;
                lbk.Init(lines.refl);
                lbk.Set("MVP", VP);
                lbk.Set("Model", I);
                lbk.Set("Color", b.color, 4);
                HLIB::Engine::RHI::DrawCall d = Draw(b.depth ? lines : linesOverlay, lb, b.count, lbk);
                d.firstVertex = b.first;
                d.lineWidth = b.width;
                pass.draws.push_back(std::move(d));
            }
        }

        // light / sky icons: re-upload when the editor sends new ones, then 32 px screen-facing quads on top
        if (ov[10] != iconRev) {
            for (auto& [k, it] : icons) if (it.tex) device->Destroy(it.tex);
            icons.clear();
            iconRev = ov[10];
        }
        float pixWorld = 2.0f * std::tan(ov[11] * 3.14159265f / 180.0f * 0.5f) / std::max(ov[12], 1.0f);
        std::vector<float> quads;
        struct IconDraw { int kind; bool sel; uint32_t first; };
        std::vector<IconDraw> iconDraws;
        for (const auto& [id, st] : ents) {
            int flags = (int)st[20];
            int kind = (int)st[24];
            if ((flags & (1 | 16)) || kind < 0 || st[25] == 0) continue;
            IconTex& it = icons[kind];
            if (!it.ok && !it.tex) {
                int iw = 0, ih = 0;
                int n = src.GetLightIcon(kind, nullptr, 0, &iw, &ih);
                if (n > 0 && n == iw * ih * 4) {
                    std::vector<uint8_t> px((size_t)n);
                    src.GetLightIcon(kind, px.data(), n, &iw, &ih);
                    HLIB::Engine::RHI::TextureDesc td{(uint32_t)iw, (uint32_t)ih, HLIB::Engine::RHI::Filter::Linear, HLIB::Engine::RHI::AddressMode::ClampToEdge};
                    auto t = device->CreateTexture2D(td, px.data());
                    if (t) { it.tex = t.Value(); it.ok = true; }
                }
            }
            Vec3 p{st[12], st[13], st[14]};
            float d = HLIB::Engine::Core::Dot(p - eye, camF);
            if (!it.ok) continue;
            if (d <= 0.01f) continue;
            float half = 16.0f * pixWorld * d;
            Vec3 a = p - camR * half - camU * half, b = p + camR * half - camU * half, c = p + camR * half + camU * half, q = p - camR * half + camU * half;
            iconDraws.push_back({kind, active == id, (uint32_t)(quads.size() / 5)});
            float v[30] = {a.x, a.y, a.z, 0, 1, b.x, b.y, b.z, 1, 1, c.x, c.y, c.z, 1, 0, a.x, a.y, a.z, 0, 1, c.x, c.y, c.z, 1, 0, q.x, q.y, q.z, 0, 0};
            quads.insert(quads.end(), v, v + 30);
        }
        if (!quads.empty()) {
            HLIB::Engine::RHI::BufferHandle qb = Buffer(quads);
            scratch.push_back(qb);
            for (const IconDraw& id : iconDraws) {
                Block ib;
                ib.Init(icon.refl);
                ib.Set("MVP", VP);
                float tint[4] = {id.sel ? 1.0f : 0.92f, id.sel ? 0.79f : 0.92f, id.sel ? 0.29f : 0.95f, 1.0f};
                ib.Set("Tint", tint, 4);
                HLIB::Engine::RHI::DrawCall d = Draw(icon, qb, 6, ib);
                d.firstVertex = id.first;
                d.textures.push_back(icons[id.kind].tex);
                pass.draws.push_back(std::move(d));
            }
        }
    }

    void DrawModeOverlay(HLIB::Engine::RHI::Pass& pass, const Mat4& VP, const std::vector<ModeBatch>& batches) {
        Mat4 I;
        for (const ModeBatch& b : batches) {
            const Shader& s = b.sprite >= 0 ? (!b.additive ? spriteBlend : b.depth ? spriteAdd : spriteOver)
                              : b.lines ? (b.depth ? lines : linesOverlay) : (b.depth ? flatBlend : flatOverlay);
            HLIB::Engine::RHI::BufferHandle buf = Buffer(b.xyz);
            scratch.push_back(buf);
            Block blk;
            blk.Init(s.refl);
            blk.Set("MVP", b.screen ? I : VP);
            blk.Set("Model", I);  // properties a shader does not have are ignored
            blk.Set("Color", b.color, 4);
            blk.Set("Shape", (float)b.sprite);
            blk.Set("Add", b.additive ? 1.0f : 0.0f);
            HLIB::Engine::RHI::DrawCall d = Draw(s, buf, (uint32_t)(b.xyz.size() / (b.sprite >= 0 ? 9 : 3)), blk);
            d.lineWidth = b.width;
            pass.draws.push_back(std::move(d));
        }
    }

    int Render(unsigned char* rgba, int w, int h) {
        for (auto b : scratch) device->Destroy(b);  // the previous Submit has completed (it waits), so these are free
        scratch.clear();
        float view[48];
        src.GetViewState(view);
        if (view[44] != 0.0f) return 0;  // a feature only the legacy renderer draws is in use
        if (w != width || h != height || !target) {
            if (target) device->Destroy(target);
            auto t = device->CreateRenderTarget((uint32_t)w, (uint32_t)h);
            if (!t) { error = t.Err().ToString(); return 0; }
            target = t.Value();
            width = w;
            height = h;
        }
        Mat4 V, P;
        std::memcpy(V.m.data(), view, 64);
        std::memcpy(P.m.data(), view + 16, 64);
        Mat4 VP = P * V;
        float eye[3] = {view[32], view[33], view[34]};
        int mode = (int)view[35];
        bool showGrid = view[36] != 0, shaded = mode == 1, sky = view[42] != 0;
        float dist = view[37], farClip = view[38], nearClip = view[47] > 0.0f ? view[47] : 0.05f;
        float lightDir[3] = {view[39], view[40], view[41]};
        float skySt[64] = {};
        float shadowSt[20] = {};
        bool realSky = shaded && sky;
        bool shadowOn = false, aoOn = false;
        Mat4 lightVP;
        float shadowBias = 0.0f;
        if (realSky) {
            src.GetSkyState(skySt);
            if (skySt[63] > 0.5f) return 0;  // custom HDRI world background: let legacy draw it for now
            if (!skyNoiseReady && skySt[62] > 0.5f) {
                int dim = 0;
                int bytes = src.GetSkyNoise(nullptr, 0, &dim);
                if (dim > 0 && bytes == dim * dim * dim * 4) {
                    std::vector<uint8_t> vol((size_t)bytes);
                    if (src.GetSkyNoise(vol.data(), bytes, &dim) == bytes) {
                        auto nt = device->CreateTexture3D({(uint32_t)dim, (uint32_t)dim, (uint32_t)dim, HLIB::Engine::RHI::Filter::Linear, HLIB::Engine::RHI::AddressMode::Repeat}, vol.data());
                        if (nt) {
                            if (skyNoise) device->Destroy(skyNoise);
                            skyNoise = nt.Value();
                            skyNoiseReady = true;
                        }
                    }
                }
            }
            src.GetShadowState(shadowSt);
            shadowOn = shadowSt[17] > 0.5f;
            if (shadowOn) {
                std::memcpy(lightVP.m.data(), shadowSt, 64);
                shadowBias = 3.0f * shadowSt[16] / (float)kShadowSize;
            }
        }

        // sync meshes once before shadow, AO, and main passes
        std::vector<std::pair<std::string, std::vector<float>>> ents;
        SyncMeshes(ents);

        // 1. Sun shadow map pass (2048x2048 single-sample packed depth)
        if (realSky && shadowOn && shadowTarget) {
            HLIB::Engine::RHI::Pass sp;
            sp.target = shadowTarget;
            sp.clearColor = {1.0f, 1.0f, 1.0f, 1.0f};
            Block sb;
            sb.Init(shadowShader.refl);
            for (const auto& [id, st] : ents) {
                int flags = (int)st[20];
                if (flags & (1 | 2 | 8)) continue;  // hidden, camera, emissive
                if (st[24] >= 0 && st[25] != 0) continue;
                MeshCache& m = meshes[id];
                if (!m.buffer || st[19] < 1.0f) continue;
                Mat4 M;
                std::memcpy(M.m.data(), st.data(), 64);
                sb.Set("LightMVP", lightVP * M);
                sp.draws.push_back(Draw(shadowShader, m.buffer, m.vertices, sb));
            }
            if (!device->Submit(sp).Ok()) shadowOn = false;
        }

        ModeFrame mf;
        if (modeOverlay) modeOverlay(mf);
        bool fogDepth = false;

        // 2. Half-res SSAO passes (normal+depth pre-pass -> 16-sample hemisphere AO -> 5x5 depth-aware blur)
        const float camF[3] = {-V.m[2], -V.m[6], -V.m[10]};
        if ((realSky || mf.fog.on) && w >= 32 && h >= 32) {
            int aw = std::max(16, w / 2), ah = std::max(16, h / 2);
            if (aw != aoW || ah != aoH || !aoGbuf) {
                if (aoGbuf) device->Destroy(aoGbuf);
                if (aoRaw) device->Destroy(aoRaw);
                if (aoBlur) device->Destroy(aoBlur);
                aoGbuf = aoRaw = aoBlur = {};
                auto g = device->CreateSampledTarget((uint32_t)aw, (uint32_t)ah, HLIB::Engine::RHI::Filter::Nearest);
                auto r = device->CreateSampledTarget((uint32_t)aw, (uint32_t)ah, HLIB::Engine::RHI::Filter::Linear);
                auto b = device->CreateSampledTarget((uint32_t)aw, (uint32_t)ah, HLIB::Engine::RHI::Filter::Linear);
                if (g && r && b) {
                    aoGbuf = g.Value(); aoRaw = r.Value(); aoBlur = b.Value();
                    aoW = aw; aoH = ah;
                }
            }
            if (aoGbuf && aoRaw && aoBlur) {
                HLIB::Engine::RHI::Pass gp;
                gp.target = aoGbuf;
                gp.clearColor = {0.5f, 0.5f, 1.0f, 1.0f};
                Block gb;
                gb.Init(aoGeoShader.refl);
                gb.Set("Eye", eye, 3);
                gb.Set("CamF", camF, 3);
                gb.Set("Near", nearClip);
                gb.Set("Far", farClip);
                for (const auto& [id, st] : ents) {
                    int flags = (int)st[20];
                    if (flags & (1 | 2)) continue;
                    if (st[24] >= 0 && st[25] != 0) continue;
                    MeshCache& m = meshes[id];
                    if (!m.buffer || st[19] < 1.0f) continue;
                    Mat4 M;
                    std::memcpy(M.m.data(), st.data(), 64);
                    gb.Set("MVP", VP * M);
                    gb.Set("Model", M);
                    gp.draws.push_back(Draw(aoGeoShader, m.buffer, m.vertices, gb));
                }
                const bool gbufOk = device->Submit(gp).Ok();
                if (mf.fog.on) {  // the same draws again at full resolution
                    if (w != fogW || h != fogH || !fogDepthTarget) {
                        if (fogDepthTarget) device->Destroy(fogDepthTarget);
                        fogDepthTarget = {};
                        if (auto t = device->CreateSampledTarget((uint32_t)w, (uint32_t)h, HLIB::Engine::RHI::Filter::Nearest)) {
                            fogDepthTarget = t.Value();
                            fogW = w; fogH = h;
                        }
                    }
                    if (fogDepthTarget) {
                        HLIB::Engine::RHI::Pass fp = gp;
                        fp.target = fogDepthTarget;
                        fogDepth = device->Submit(fp).Ok();
                    }
                }
                if (gbufOk && realSky) {
                    HLIB::Engine::RHI::Pass ap;
                    ap.target = aoRaw;
                    ap.clearColor = {1.0f, 1.0f, 1.0f, 1.0f};
                    Block ab;
                    ab.Init(aoShader.refl);
                    ab.Set("VP", VP);
                    ab.Set("Eye", eye, 3);
                    ab.Set("CamR", skySt + 51, 3);
                    ab.Set("CamU", skySt + 54, 3);
                    ab.Set("CamF", skySt + 57, 3);
                    ab.Set("TanHalf", skySt[60]);
                    ab.Set("Aspect", skySt[61]);
                    ab.Set("Near", nearClip);
                    ab.Set("Far", farClip);
                    ab.Set("Strength", 1.0f);
                    HLIB::Engine::RHI::DrawCall ad = Draw(aoShader, bgTriangle, 3, ab);
                    ad.textures.push_back(device->TargetTexture(aoGbuf));
                    ap.draws.push_back(std::move(ad));
                    if (device->Submit(ap).Ok()) {
                        HLIB::Engine::RHI::Pass bp;
                        bp.target = aoBlur;
                        bp.clearColor = {1.0f, 1.0f, 1.0f, 1.0f};
                        Block bb;
                        bb.Init(aoBlurShader.refl);
                        float invSz[2] = {1.0f / (float)aoW, 1.0f / (float)aoH};
                        bb.Set("InvSize", invSz, 2);
                        bb.Set("Near", nearClip);
                        bb.Set("Far", farClip);
                        HLIB::Engine::RHI::DrawCall bd = Draw(aoBlurShader, bgTriangle, 3, bb);
                        bd.textures.push_back(device->TargetTexture(aoRaw));
                        bd.textures.push_back(device->TargetTexture(aoGbuf));
                        bp.draws.push_back(std::move(bd));
                        if (device->Submit(bp).Ok()) aoOn = true;
                    }
                }
            }
        }

        HLIB::Engine::RHI::Pass pass;
        pass.target = target;
        pass.clearColor = {0.1f, 0.1f, 0.12f, 1};

        if (realSky) {
            Block sb;
            sb.Init(skyShader.refl);
            sb.Set("CamR", skySt + 51, 3);
            sb.Set("CamU", skySt + 54, 3);
            sb.Set("CamF", skySt + 57, 3);
            sb.Set("TanHalf", skySt[60]);
            sb.Set("Aspect", skySt[61]);
            sb.Set("SunDir", skySt + 0, 3);
            sb.Set("SunCol", skySt + 3, 3);
            sb.Set("SkyUp", skySt + 6, 3);
            sb.Set("SkyDown", skySt + 9, 3);
            sb.Set("Exposure", skySt[18]);
            sb.Set("EyeAlt", skySt[19]);
            sb.Set("E", skySt[20]);
            sb.Set("Night", skySt[21]);
            sb.Set("SkyGain", skySt[22]);
            sb.Set("Time", skySt[23]);
            sb.Set("Coverage", skyNoiseReady ? skySt[24] : 0.0f);
            sb.Set("CloudDen", skySt[25]);
            sb.Set("CloudBottom", skySt[26]);
            sb.Set("CloudTop", skySt[27]);
            sb.Set("MoonOn", skySt[28]);
            sb.Set("MoonSize", skySt[29]);
            sb.Set("MoonGlow", skySt[30]);
            sb.Set("Stars", skySt[31]);
            sb.Set("MoonPhase", skySt[32]);
            sb.Set("MoonCol", skySt + 33, 3);
            sb.Set("StormOn", skySt[36]);
            sb.Set("StormR", skySt[37]);
            sb.Set("StormEye", skySt[38]);
            sb.Set("StormSpin", skySt[39]);
            sb.Set("StormDark", skySt[40]);
            sb.Set("StormC", skySt + 41, 2);
            sb.Set("Tornado", skySt + 43, 4);
            sb.Set("TornadoAnim", skySt + 47, 4);
            HLIB::Engine::RHI::DrawCall sd = Draw(skyShader, bgTriangle, 3, sb);
            sd.textures.push_back(skyNoise);
            pass.draws.push_back(std::move(sd));
        } else {
            Block bg;
            bg.Init(background.refl);
            float top[4] = {0.40f, 0.39f, 0.37f, 1}, bottom[4] = {0.62f, 0.59f, 0.54f, 1}, flat[4] = {0.16f, 0.16f, 0.19f, 1};
            bg.Set("Top", shaded ? top : flat, 4);
            bg.Set("Bottom", shaded ? bottom : flat, 4);
            pass.draws.push_back(Draw(background, bgTriangle, 3, bg));
        }

        std::vector<HLIB::Engine::RHI::DrawCall> gridDraws;
        // grid levels (1 m, 10 m, ... as the view zooms out) and the X / Z axes
        Block ln;
        ln.Init(lines.refl);
        ln.Set("Eye", eye, 3);
        ln.Set("Bias", 3.0e-5f);
        float gridCol[4] = {0.80f, 0.80f, 0.85f, shaded && sky ? 0.35f : shaded ? 0.55f : 0.25f};
        for (float s = 1; showGrid && s <= 100000.0f; s *= 10) {
            if (s > 1 && dist < s * 1.5f) break;
            if (s * 50 > farClip * 4) break;
            Mat4 S = Mat4::TRS({0, 0, 0}, {}, {s, s, s});
            ln.Set("MVP", VP * S);
            ln.Set("Model", S);
            ln.Set("Fade", std::max(38.0f, dist * 6.0f) * std::min(s, 10.0f));
            ln.Set("Color", gridCol, 4);
            gridDraws.push_back(Draw(lines, grid, gridVerts, ln));
        }
        Mat4 L = Mat4::TRS({0, 0, 0}, {}, {farClip, farClip, farClip});
        ln.Set("MVP", VP * L);
        ln.Set("Model", L);
        ln.Set("Fade", std::max(38.0f, dist * 6.0f) * 10.0f);
        float xCol[4] = {0.85f, 0.25f, 0.25f, 0.9f}, zCol[4] = {0.3f, 0.75f, 0.3f, 0.9f};
        ln.Set("Color", xCol, 4);
        gridDraws.push_back(Draw(lines, axisX, 2, ln));
        ln.Set("Color", zCol, 4);
        gridDraws.push_back(Draw(lines, axisZ, 2, ln));

        if (!mf.fog.on) pass.draws.insert(pass.draws.end(), gridDraws.begin(), gridDraws.end());

        // entities: opaque first, then transparent (no depth write), like the legacy two passes
        Block mb;
        mb.Init(mesh.refl);
        mb.Set("LightDir", lightDir, 3);
        mb.Set("Eye", eye, 3);
        mb.Set("Real", realSky ? 1.0f : 0.0f);
        float vpSz[2] = {(float)w, (float)h};
        mb.Set("ViewportSize", vpSz, 2);
        mb.Set("ShadowOn", (realSky && shadowOn) ? 1.0f : 0.0f);
        mb.Set("AOOn", (realSky && aoOn) ? 1.0f : 0.0f);
        if (realSky) {
            mb.Set("SunDir", skySt + 0, 3);
            mb.Set("SunCol", skySt + 3, 3);
            mb.Set("SkyUp", skySt + 6, 3);
            mb.Set("SkyDown", skySt + 9, 3);
            mb.Set("FogCol", skySt + 12, 3);
            mb.Set("FogSun", skySt + 15, 3);
            mb.Set("Exposure", skySt[18]);
            mb.Set("LightVP", lightVP);
            mb.Set("ShadowBias", shadowBias);
            mb.Set("ShadowTexel", 1.0f / (float)kShadowSize);
        }
        HLIB::Engine::RHI::TextureHandle shadowTex = (realSky && shadowOn && shadowTarget) ? device->TargetTexture(shadowTarget) : whiteTex;
        HLIB::Engine::RHI::TextureHandle aoTex = (realSky && aoOn && aoBlur) ? device->TargetTexture(aoBlur) : whiteTex;
        for (int passIdx = 0; passIdx < 2; ++passIdx)
            for (auto& [id, st] : ents) {
                int flags = (int)st[20];
                if (flags & (1 | 2)) continue;                 // hidden, camera
                if (st[24] >= 0 && st[25] != 0) continue;      // light / sky entity shown as its icon
                MeshCache& m = meshes[id];
                if (!m.buffer) continue;
                bool transparent = st[19] < 1.0f;
                if (transparent != (passIdx == 1)) continue;
                Mat4 M;
                std::memcpy(M.m.data(), st.data(), 64);
                float c[4] = {st[16], st[17], st[18], st[19]};
                if (mode == 3) c[0] = c[1] = c[2] = 0.72f;
                mb.Set("MVP", VP * M);
                mb.Set("Model", M);
                mb.Set("Color", c, 4);
                mb.Set("Lit", (mode == 2 || (flags & 8)) ? 0.0f : 1.0f);
                HLIB::Engine::RHI::DrawCall dc = Draw(transparent ? meshBlend : mesh, m.buffer, m.vertices, mb);
                dc.textures = {m.albedoTex ? m.albedoTex : whiteTex, shadowTex, aoTex};
                pass.draws.push_back(std::move(dc));
            }

        if (mf.fog.on && fogDepth) {
            const ModeFog& f = mf.fog;
            Block fb;
            fb.Init(fogShader.refl);
            float right[3] = {V.m[0], V.m[4], V.m[8]}, up[3] = {V.m[1], V.m[5], V.m[9]}, fwd[3] = {-V.m[2], -V.m[6], -V.m[10]};
            fb.Set("Eye", eye, 3);
            fb.Set("CamR", right, 3);
            fb.Set("CamU", up, 3);
            fb.Set("CamF", fwd, 3);
            fb.Set("TanHalf", 1.0f / P.m[5]);
            fb.Set("Aspect", (float)w / (float)h);
            fb.Set("Near", nearClip);
            fb.Set("Far", farClip);
            fb.Set("FogFar", std::min(farClip, 4000.0f));
            fb.Set("Sun", f.sun, 3);
            fb.Set("Amb", f.amb, 3);
            fb.Set("WindDir", f.windDir, 2);
            fb.Set("Density", f.density);
            fb.Set("Height", f.height);
            fb.Set("Noise", f.noise);
            fb.Set("Time", f.time);
            fb.Set("Wind", f.wind);
            fb.Set("SunI", f.sunI);
            fb.Set("Scatter", f.scatter);
            HLIB::Engine::RHI::DrawCall d = Draw(fogShader, bgTriangle, 3, fb);
            d.textures.push_back(device->TargetTexture(fogDepthTarget));
            pass.draws.push_back(std::move(d));
        }
        // the grid goes over the fog, as in the legacy viewport (its lines carry depth there)
        if (mf.fog.on) pass.draws.insert(pass.draws.end(), gridDraws.begin(), gridDraws.end());
        DrawModeOverlay(pass, VP, mf.batches);
        Overlays(pass, ents, VP, V, eye);

        // orientation triad: legacy layout (top-right square of max(60, min(w,h)/8) px, 8 px in, 40 degree perspective)
        float sz = (float)std::max(60, std::min(w, h) / 8);
        Mat4 rot = V;
        rot.m[12] = rot.m[13] = rot.m[14] = 0;
        Mat4 local = Mat4::Perspective(40.0f * 3.14159265f / 180.0f, 1, 0.1f, 10) * Mat4::TRS({0, 0, -3}, {}, {1, 1, 1}) * rot;
        float cx = 1.0f - 2.0f * (8 + sz * 0.5f) / (float)w, cy = 1.0f - 2.0f * (8 + sz * 0.5f) / (float)h;
        Mat4 toCorner;  // local NDC square -> its corner of the full viewport
        toCorner.m = {sz / w, 0, 0, 0, 0, sz / h, 0, 0, 0, 0, 1, 0, cx, cy, 0, 1};
        Block tb;
        tb.Init(linesOverlay.refl);
        Mat4 I;
        tb.Set("Model", I);
        tb.Set("MVP", toCorner * local);
        const float cols[3][4] = {{0.95f, 0.3f, 0.3f, 1}, {0.4f, 0.9f, 0.4f, 1}, {0.35f, 0.55f, 1.0f, 1}};
        static const float axes[3][6] = {{0, 0, 0, 1, 0, 0}, {0, 0, 0, 0, 1, 0}, {0, 0, 0, 0, 0, 1}};
        if (!triad[0])
            for (int a = 0; a < 3; ++a) triad[a] = Buffer(std::vector<float>(axes[a], axes[a] + 6));
        for (int a = 0; a < 3; ++a) {
            tb.Set("Color", cols[a], 4);
            pass.draws.push_back(Draw(linesOverlay, triad[a], 2, tb));
            pass.draws.back().lineWidth = 2.5f;
        }

        if (auto e = device->Submit(pass); !e.Ok()) { error = e.ToString(); return 0; }
        if (auto e = device->ReadPixelsInto(target, rgba, (size_t)w * h * 4); !e.Ok()) { error = e.ToString(); return 0; }
        return 1;
    }

    HLIB::Engine::RHI::BufferHandle triad[3];
};

extern "C" {

HR_Viewport* HR_Create(const HR_SceneSource* source, char* err, int errCap) {
    auto put = [&](const std::string& m) {
        if (err && errCap > 0) {
            size_t n = std::min(m.size(), (size_t)errCap - 1);
            std::memcpy(err, m.data(), n);
            err[n] = 0;
        }
    };
    if (!source || source->abiVersion != HR_ABI_VERSION || !source->GetEntityCount || !source->GetEntityId || !source->GetEntityState ||
        !source->GetEntityDrawData || !source->GetViewState || !source->GetSelection || !source->GetSkyState || !source->GetSkyNoise ||
        !source->GetShadowState || !source->GetEntityTexture) {
        put("HR_Create: the scene source is incomplete or has another ABI version (the viewport library is too old)");
        return nullptr;
    }
    auto vp = std::make_unique<HR_Viewport>();
    if (!vp->Init(*source)) {
        put(vp->error);
        return nullptr;
    }
    return vp.release();
}

int HR_Render(HR_Viewport* vp, unsigned char* rgba, int width, int height) {
    if (!vp || !rgba || width <= 0 || height <= 0) return 0;
    try {
        return vp->Render(rgba, width, height);
    } catch (const std::exception& e) {  // never let an exception cross the C boundary into HENGINECore
        vp->error = e.what();
        return 0;
    }
}

}  // extern "C"

void HR_SetModeOverlay(HR_Viewport* vp, ModeOverlayFn fn) { if (vp) vp->modeOverlay = fn; }

extern "C" {

const char* HR_DeviceName(HR_Viewport* vp) { return vp ? vp->deviceName.c_str() : ""; }
const char* HR_LastError(HR_Viewport* vp) { return vp ? vp->error.c_str() : ""; }
void HR_Destroy(HR_Viewport* vp) { delete vp; }

}  // extern "C"
