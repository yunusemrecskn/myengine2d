#include "RHI/GLDevice.h"
#include "RHI/ScissorBounds.h"
#include "RHI/TextureBounds.h"
#include "Core/Log.h"
#include <GL/glew.h>
#include <SDL2/SDL.h>
#include <glm/gtc/type_ptr.hpp>
#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>

// ═══════════════════════════════════════════════════════════════════════════
//  Batch shader'ı (GLSL 330 — GL 3.3 ve macOS 4.1 Core'da aynı)
// ═══════════════════════════════════════════════════════════════════════════
// Quad başına tek instance (QuadInstance, RHITypes.h). Köşe numarası
// gl_VertexID'den gelir: index buffer 0,1,2, 2,3,0 → 0..3 = BL, BR, TR, TL.
static const char* kVertexSrc = R"(
    #version 330 core
    layout(location = 0) in vec3  iCenter;
    layout(location = 1) in float iTexIndex; // doku kodu (RHITypes.h, packTexCode)
    layout(location = 2) in vec4  iAxes;     // xy = X ekseni, zw = Y ekseni
    layout(location = 3) in vec4  iUVRect;   // xy = offset, zw = boyut
    layout(location = 4) in vec4  iColor0;   // RGBA8 normalize, köşe sırasıyla
    layout(location = 5) in vec4  iColor1;
    layout(location = 6) in vec4  iColor2;
    layout(location = 7) in vec4  iColor3;

    uniform mat4 u_VP;

    out vec4 vColor;
    out vec2 vUV;
    flat out int vTexCode;
    out vec2 vWorldPos;
    flat out vec4 vAxes;
    out vec2 vScreenUV;   // kullanıcı shader'ları: SCREEN_UV (0,0 = sol alt)

    const vec2 kLocal[4] = vec2[4](vec2(-0.5, -0.5), vec2( 0.5, -0.5),
                                   vec2( 0.5,  0.5), vec2(-0.5,  0.5));

    void main() {
        int  vid   = gl_VertexID;
        vec2 local = kLocal[vid];
        vec2 pos   = iCenter.xy + iAxes.xy * local.x + iAxes.zw * local.y;
        vec4 colors[4] = vec4[4](iColor0, iColor1, iColor2, iColor3);
        vColor    = colors[vid];
        vUV       = iUVRect.xy + iUVRect.zw * (local + 0.5);
        vTexCode  = int(iTexIndex + 0.5);
        vWorldPos = pos;
        vAxes = vec4(iAxes.xy / max(length(iAxes.xy), 1e-6) * (iUVRect.z < 0.0 ? -1.0 : 1.0),
                     iAxes.zw / max(length(iAxes.zw), 1e-6) * (iUVRect.w < 0.0 ? -1.0 : 1.0));
        gl_Position = u_VP * vec4(pos, iCenter.z, 1.0);
        vScreenUV = gl_Position.xy / gl_Position.w * 0.5 + 0.5;
    }
)";

// Mesh (üçgen listesi) — köşeler hazır; çıkışlar quad vertex shader'ıyla aynı
// (fragment shader ortak). Düzen: RHITypes.h, MeshVertex.
static const char* kMeshVertexSrc = R"(
    #version 330 core
    layout(location = 0) in vec3  aPosition;
    layout(location = 1) in float aTexCode;
    layout(location = 2) in vec2  aUV;
    layout(location = 3) in vec4  aColor;

    uniform mat4 u_VP;

    out vec4 vColor;
    out vec2 vUV;
    flat out int vTexCode;
    out vec2 vWorldPos;
    flat out vec4 vAxes;
    out vec2 vScreenUV;

    void main() {
        vColor    = aColor;
        vUV       = aUV;
        vTexCode  = int(aTexCode + 0.5);
        vWorldPos = aPosition.xy;
        vAxes     = vec4(1.0, 0.0, 0.0, 1.0);
        gl_Position = u_VP * vec4(aPosition, 1.0);
        vScreenUV = gl_Position.xy / gl_Position.w * 0.5 + 0.5;
    }
)";

// GLSL 330 sampler array'ini runtime index'lemez; explicit if-else zinciri.
// Aydınlatma bloğu (u_Lighting) RHITypes.h'deki LightingUniforms ile aynı.
static const char* kFragmentSrc = R"(
    #version 330 core
    in vec4 vColor;
    in vec2 vUV;
    flat in int vTexCode;
    in vec2 vWorldPos;
    flat in vec4 vAxes;

    out vec4 FragColor;

    uniform sampler2D u_Textures[16];
    uniform vec4 u_Lighting[98];   // 0 = ortam, 1 = bilgi, 2.. = ışıklar (3'er, en çok 32)

    vec4 sampleSlot(int s, vec2 uv) {
        if      (s ==  0) return texture(u_Textures[0],  uv);
        else if (s ==  1) return texture(u_Textures[1],  uv);
        else if (s ==  2) return texture(u_Textures[2],  uv);
        else if (s ==  3) return texture(u_Textures[3],  uv);
        else if (s ==  4) return texture(u_Textures[4],  uv);
        else if (s ==  5) return texture(u_Textures[5],  uv);
        else if (s ==  6) return texture(u_Textures[6],  uv);
        else if (s ==  7) return texture(u_Textures[7],  uv);
        else if (s ==  8) return texture(u_Textures[8],  uv);
        else if (s ==  9) return texture(u_Textures[9],  uv);
        else if (s == 10) return texture(u_Textures[10], uv);
        else if (s == 11) return texture(u_Textures[11], uv);
        else if (s == 12) return texture(u_Textures[12], uv);
        else if (s == 13) return texture(u_Textures[13], uv);
        else if (s == 14) return texture(u_Textures[14], uv);
        return texture(u_Textures[15], uv);
    }

    vec2 slotSize(int s) {
        if (s ==  0) return vec2(textureSize(u_Textures[0], 0));
        else if (s ==  1) return vec2(textureSize(u_Textures[1], 0));
        else if (s ==  2) return vec2(textureSize(u_Textures[2], 0));
        else if (s ==  3) return vec2(textureSize(u_Textures[3], 0));
        else if (s ==  4) return vec2(textureSize(u_Textures[4], 0));
        else if (s ==  5) return vec2(textureSize(u_Textures[5], 0));
        else if (s ==  6) return vec2(textureSize(u_Textures[6], 0));
        else if (s ==  7) return vec2(textureSize(u_Textures[7], 0));
        else if (s ==  8) return vec2(textureSize(u_Textures[8], 0));
        else if (s ==  9) return vec2(textureSize(u_Textures[9], 0));
        else if (s == 10) return vec2(textureSize(u_Textures[10], 0));
        else if (s == 11) return vec2(textureSize(u_Textures[11], 0));
        else if (s == 12) return vec2(textureSize(u_Textures[12], 0));
        else if (s == 13) return vec2(textureSize(u_Textures[13], 0));
        else if (s == 14) return vec2(textureSize(u_Textures[14], 0));
        return vec2(textureSize(u_Textures[15], 0));
    }

    float shadowFactor(float row, vec2 d, float dist, float soft) {
        float u = atan(d.y, d.x) * 0.15915494 + 0.5;
        float v = (row + 0.5) / max(u_Lighting[1].z, 1.0);
        float lit = 0.0;
        for (int k = -2; k <= 2; ++k) {
            float uu = fract(u + float(k) * soft / u_Lighting[1].y);
            vec2 enc = texture(u_Textures[15], vec2(uu, v)).rg;
            float occ = (round(enc.r * 255.0) * 256.0 + round(enc.g * 255.0)) / 65535.0;
            lit += dist <= occ + 0.004 ? 1.0 : 0.0;
        }
        return lit * 0.2;
    }

    void main() {
        int  slot     = vTexCode & 15;
        int  nslot    = ((vTexCode >> 4) & 31) - 1;
        bool unshaded = (vTexCode & 512) != 0;
        vec4 tex = sampleSlot(slot, vUV);
        // Mesafe alanlı yazı (SDF, bit 1024): alfa kenara uzaklıktır (atlas
        // pikseli başına 0.0996). Kenar ekrandaki bir piksel genişliğinde
        // yumuşatılır; genişlik UV türevinden (tekdüze akışta) hesaplanır.
        vec2 uvStep = fwidth(vUV);
        if ((vTexCode & 1024) != 0) {
            float w = max(length(uvStep * slotSize(slot)) * 0.0697, 1e-4);
            tex = vec4(1.0, 1.0, 1.0, smoothstep(0.5 - w, 0.5 + w, tex.a));
        }
        vec4 c = tex * vColor;

        if (u_Lighting[0].a > 0.5 && !unshaded) {
            vec3 n = vec3(0.0, 0.0, 1.0);
            bool normalMapped = nslot >= 0;
            if (normalMapped) {
                vec3 t = sampleSlot(nslot, vUV).rgb * 2.0 - 1.0;
                n = normalize(vec3(vAxes.xy * t.x + vAxes.zw * t.y, t.z));
            }
            vec3 light = u_Lighting[0].rgb;
            int count = int(u_Lighting[1].x);
            for (int i = 0; i < count; ++i) {
                vec4 pr = u_Lighting[2 + i * 3];
                vec4 cf = u_Lighting[3 + i * 3];
                vec4 sh = u_Lighting[4 + i * 3];
                vec2 d = vWorldPos - pr.xy;
                float dist = length(d) / pr.z;
                if (dist >= 1.0) continue;
                float att = pow(1.0 - dist, cf.w);
                if (normalMapped) att *= max(dot(n, normalize(vec3(-d, pr.w))), 0.0);
                if (sh.x >= 0.0) att *= shadowFactor(sh.x, d, dist, sh.y);
                light += cf.rgb * att;
            }
            c.rgb *= light;
        }
        // Ön-çarpılmış çıktı: karışım modları (RHITypes.h, BlendMode) buna göre.
        FragColor = vec4(c.rgb * c.a, c.a);
    }
)";

// ═══════════════════════════════════════════════════════════════════════════
//  Tam ekran (post-processing) shader'ı — RHI/shaders/post.* ile aynı
// ═══════════════════════════════════════════════════════════════════════════
static const char* kPostVertexSrc = R"(
    #version 330 core
    uniform float u_FlipY;
    out vec2 vUV;
    void main() {
        vec2 pos = vec2(float((gl_VertexID << 1) & 2), float(gl_VertexID & 2)) * 2.0 - 1.0;
        vUV = pos * 0.5 + 0.5;
        gl_Position = vec4(pos.x, pos.y * u_FlipY, 0.0, 1.0);
    }
)";

static const char* kPostFragmentSrc = R"(
    #version 330 core
    uniform vec4  u_Params[4];
    uniform float u_Pass;
    uniform sampler2D uTex0;
    uniform sampler2D uTex1;
    in vec2 vUV;
    out vec4 FragColor;

    void main() {
        int pass = int(u_Pass + 0.5);
        vec2 uv = vUV;
        vec4 p0 = u_Params[0];

        if (pass == 1 || pass == 5) {
            vec2 t = p0.xy * 0.5;
            vec3 c;
            if (pass == 5) c = texture(uTex0, uv).rgb;
            else {
            c = texture(uTex0, uv + vec2(-t.x, -t.y)).rgb + texture(uTex0, uv + vec2(t.x, -t.y)).rgb +
                     texture(uTex0, uv + vec2(-t.x,  t.y)).rgb + texture(uTex0, uv + vec2(t.x,  t.y)).rgb;
            c *= 0.25;
            }
            float br = max(c.r, max(c.g, c.b));
            float knee = max(p0.w, 1e-4);
            float soft = clamp(br - p0.z + knee, 0.0, 2.0 * knee);
            soft = soft * soft / (4.0 * knee + 1e-5);
            float contrib = max(soft, br - p0.z) / max(br, 1e-5);
            FragColor = vec4(c * contrib, 1.0);
            return;
        }
        if (pass == 6) { FragColor = vec4(texture(uTex0, uv).rgb, 1.0); return; }
        if (pass == 2) {
            vec2 h = p0.xy * 0.5;
            vec3 s = texture(uTex0, uv).rgb * 4.0;
            s += texture(uTex0, uv - h).rgb;
            s += texture(uTex0, uv + h).rgb;
            s += texture(uTex0, uv + vec2(h.x, -h.y)).rgb;
            s += texture(uTex0, uv - vec2(h.x, -h.y)).rgb;
            FragColor = vec4(s * 0.125, 1.0);
            return;
        }
        if (pass == 3) {
            vec2 h = p0.xy * 0.5 * p0.z;
            vec3 s = texture(uTex0, uv + vec2(-2.0 * h.x, 0.0)).rgb;
            s += texture(uTex0, uv + vec2(-h.x,  h.y)).rgb * 2.0;
            s += texture(uTex0, uv + vec2(0.0,  2.0 * h.y)).rgb;
            s += texture(uTex0, uv + vec2( h.x,  h.y)).rgb * 2.0;
            s += texture(uTex0, uv + vec2( 2.0 * h.x, 0.0)).rgb;
            s += texture(uTex0, uv + vec2( h.x, -h.y)).rgb * 2.0;
            s += texture(uTex0, uv + vec2(0.0, -2.0 * h.y)).rgb;
            s += texture(uTex0, uv + vec2(-h.x, -h.y)).rgb * 2.0;
            FragColor = vec4(s / 12.0, 1.0);
            return;
        }
        if (pass == 4) {
            vec3 c = texture(uTex0, uv).rgb;
            if (p0.y > 0.5) c += texture(uTex1, uv).rgb * p0.x;
            vec4 p1 = u_Params[1];
            vec4 p2 = u_Params[2];
            vec4 p3 = u_Params[3];
            if (p1.w > 0.5) {
                c *= p1.x;
                c = (c - 0.5) * p1.y + 0.5;
                float l = dot(c, vec3(0.2126, 0.7152, 0.0722));
                c = mix(vec3(l), c, p1.z);
                c *= p2.rgb;
            }
            if (p3.w > 0.5) {
                vec2 aspect = vec2(p2.w, 1.0);
                float d = length((uv - 0.5) * 2.0 * aspect) / length(aspect);
                float v = smoothstep(clamp(1.0 - p0.w, 0.0, 0.99), 1.0, d);
                c = mix(c, p3.rgb, v * p0.z);
            }
            FragColor = vec4(max(c, vec3(0.0)), 1.0);
            return;
        }
        FragColor = texture(uTex0, uv);
    }
)";

namespace {

// BlendMode → GL karışım durumu (kaynak ön-çarpılmış). Metal ve Vulkan
// backend'lerindeki tablolarla birebir aynıdır.
struct GLBlend {
    GLenum rgbOp, srcRGB, dstRGB;
    GLenum alphaOp, srcA, dstA;
};
GLBlend glBlendFor(BlendMode mode) {
    switch (mode) {
    case BlendMode::Add:
        return { GL_FUNC_ADD, GL_ONE, GL_ONE, GL_FUNC_ADD, GL_ONE, GL_ONE };
    case BlendMode::Subtract:
        return { GL_FUNC_REVERSE_SUBTRACT, GL_ONE, GL_ONE, GL_FUNC_ADD, GL_ZERO, GL_ONE };
    case BlendMode::Multiply:
        return { GL_FUNC_ADD, GL_DST_COLOR, GL_ONE_MINUS_SRC_ALPHA,
                 GL_FUNC_ADD, GL_ZERO, GL_ONE };
    case BlendMode::Mix:
    default:
        return { GL_FUNC_ADD, GL_ONE, GL_ONE_MINUS_SRC_ALPHA,
                 GL_FUNC_ADD, GL_ONE, GL_ONE_MINUS_SRC_ALPHA };
    }
}

void applyGLBlend(BlendMode mode) {
    const GLBlend b = glBlendFor(mode);
    glBlendEquationSeparate(b.rgbOp, b.alphaOp);
    glBlendFuncSeparate(b.srcRGB, b.dstRGB, b.srcA, b.dstA);
}

GLint glWrapFor(TextureWrap wrap) {
    switch (wrap) {
    case TextureWrap::Repeat: return GL_REPEAT;
    case TextureWrap::Mirror: return GL_MIRRORED_REPEAT;
    default:                  return GL_CLAMP_TO_EDGE;
    }
}

}  // namespace

// Hata olursa 0 döner; günlük error'a yazılır (nullptr → LOG_ERROR).
static unsigned int compileProgram(const char* vs, const char* fs, std::string* error = nullptr) {
    bool failed = false;
    auto report = [&](const char* what, const char* log) {
        failed = true;
        if (error) *error += std::string(what) + ": " + log;
        else LOG_ERROR("Shader " << what << " error: " << log);
    };
    auto compile = [&](GLenum type, const char* src) -> unsigned int {
        unsigned int s = glCreateShader(type);
        glShaderSource(s, 1, &src, nullptr);
        glCompileShader(s);
        int ok = 0;
        glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
        if (!ok) {
            char log[1024];
            glGetShaderInfoLog(s, sizeof(log), nullptr, log);
            report("compile", log);
        }
        return s;
    };
    unsigned int v = compile(GL_VERTEX_SHADER, vs);
    unsigned int f = compile(GL_FRAGMENT_SHADER, fs);
    unsigned int p = glCreateProgram();
    glAttachShader(p, v);
    glAttachShader(p, f);
    glLinkProgram(p);
    int ok = 0;
    glGetProgramiv(p, GL_LINK_STATUS, &ok);
    if (!ok) {
        char log[1024];
        glGetProgramInfoLog(p, sizeof(log), nullptr, log);
        report("link", log);
    }
    glDeleteShader(v);
    glDeleteShader(f);
    if (failed && error) {
        glDeleteProgram(p);
        return 0;
    }
    return p;
}

GLDevice::~GLDevice() { shutdown(); }

// ═══════════════════════════════════════════════════════════════════════════
//  Yaşam döngüsü
// ═══════════════════════════════════════════════════════════════════════════
bool GLDevice::init(SDL_Window* window, bool vsync) {
    resolveFrameDepth(0); // OpenGL queue depth is managed by the driver.
    m_readbacks.configure(readbackLimits());
    m_window = window;

    m_glContext = SDL_GL_CreateContext(window);
    if (!m_glContext) {
        LOG_ERROR("OpenGL context oluşturulamadı: " << SDL_GetError());
        return false;
    }
    if (SDL_GL_MakeCurrent(window, m_glContext) != 0) {
        LOG_ERROR("OpenGL context etkinleştirilemedi: " << SDL_GetError());
        shutdown();
        return false;
    }
    if (SDL_GL_SetSwapInterval(vsync ? 1 : 0) != 0)
        LOG_WARN("VSync ayarlanamadı: " << SDL_GetError());

    glewExperimental = GL_TRUE;
    GLenum glewErr = glewInit();
    if (glewErr != GLEW_OK) {
        LOG_ERROR("GLEW başlatılamadı: " << glewGetErrorString(glewErr));
        shutdown();
        return false;
    }
    // A legacy context can still initialize GLEW successfully while modern
    // entry points remain null. Reject it before creating batch resources.
    if (!GLEW_VERSION_3_3) {
        const auto* version = reinterpret_cast<const char*>(glGetString(GL_VERSION));
        LOG_ERROR("OpenGL 3.3 veya üstü gerekli; sürücü: " << (version ? version : "bilinmiyor"));
        shutdown();
        return false;
    }
    // GLEW Core profilde destek sorgularken benign GL_INVALID_ENUM bırakabilir.
    while (glGetError() != GL_NO_ERROR) {}
    // Batch shader declares 16 samplers. Validate the actual fragment and
    // combined budgets before creating programs or binding texture slots.
    GLint fragmentUnits=0,combinedUnits=0;
    glGetIntegerv(GL_MAX_TEXTURE_IMAGE_UNITS,&fragmentUnits);
    glGetIntegerv(GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS,&combinedUnits);
    if (std::min(fragmentUnits,combinedUnits)<static_cast<GLint>(RHI::kMaxBatchTextures)) {
        LOG_ERROR("OpenGL batch icin yetersiz doku slotu: " << fragmentUnits << "/" << combinedUnits);
        shutdown();
        return false;
    }
    GLint textureLimit=0,targetLimit=0;glGetIntegerv(GL_MAX_TEXTURE_SIZE,&textureLimit);glGetIntegerv(GL_MAX_RENDERBUFFER_SIZE,&targetLimit);
    m_maxTextureDimension=std::uint32_t(std::max(textureLimit,0));
    m_maxTargetDimension=std::uint32_t(std::max(0,std::min(textureLimit,targetLimit)));

    const char* renderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* version  = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    m_deviceName = std::string(renderer ? renderer : "OpenGL") +
                   " (GL " + (version ? version : "?") + ")";

    SDL_GL_GetDrawableSize(window, &m_drawableWidth, &m_drawableHeight);
    glViewport(0, 0, m_drawableWidth, m_drawableHeight);

    createBatchResources();

    // GPU zamanlayıcısı (GL 3.3 çekirdeği / ARB_timer_query).
    m_timersSupported = GLEW_VERSION_3_3 || GLEW_ARB_timer_query;
    if (m_timersSupported) glGenQueries(kTimerQueries, m_timerQueries);

    glEnable(GL_BLEND);
    applyGLBlend(BlendMode::Mix);

    LOG_INFO("RHI: OpenGL — " << m_deviceName);
    markResourceOwnerReady();
    return true;
}

void GLDevice::createBatchResources() {
    m_maxQuadsPerBatch = RHI::kMaxQuadsPerBatch;

    glGenVertexArrays(1, &m_vao);
    glBindVertexArray(m_vao);

    // Halka instance buffer'ı — birkaç batch'lik alan; bkz. submitBatch.
    m_ringCapacity = kRingBatches * RHI::kMaxInstanceBytesPerBatch;
    m_ringOffset   = 0;
    glGenBuffers(1, &m_vbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);
    ++m_frameCounters.bufferAllocations;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_ringCapacity),
                 nullptr, GL_STREAM_DRAW);

    // Instance başına bir kez ilerleyen 8 attribute (divisor = 1). İşaretçiler
    // her batch'te halkadaki bölgeye göre yeniden ayarlanır.
    for (GLuint loc = 0; loc < 8; ++loc) {
        glEnableVertexAttribArray(loc);
        glVertexAttribDivisor(loc, 1);
    }
    pointInstanceAttributes(0);

    // Tek quad'ın index deseni (0,1,2, 2,3,0); instance'lar paylaşır.
    glGenBuffers(1, &m_ibo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_ibo);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(RHI::kQuadIndices),
                 RHI::kQuadIndices, GL_STATIC_DRAW);

    // Kullanılmayan sampler unit'lerine bağlanacak 1x1 beyaz doku. macOS'un GL
    // sürücüsü bütün sampler unit'lerinin geçerli bir dokuya bakmasını bekler.
    const std::uint32_t white = 0xFFFFFFFFu;
    TextureDesc desc;
    desc.pixels = &white;
    desc.width = desc.height = 1;
    desc.channels = 4;
    desc.filter = TextureFilter::Nearest;
    desc.generateMipmaps = false;
    desc.debugName = "rhi_white_fallback";
    m_fallbackTexture = createTexture(desc);

    initProgram(m_quadProgram, kVertexSrc);
    initProgram(m_meshProgram, kMeshVertexSrc);

    // Mesh: akış tamponları + MeshVertex öznitelikleri (köşe başına).
    glGenVertexArrays(1, &m_meshVao);
    glBindVertexArray(m_meshVao);
    glGenBuffers(1, &m_meshVbo);
    glGenBuffers(1, &m_meshIbo);
    glBindBuffer(GL_ARRAY_BUFFER, m_meshVbo);
    glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, m_meshIbo);
    const GLsizei mstride = static_cast<GLsizei>(sizeof(MeshVertex));
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, mstride,
                          reinterpret_cast<const void*>(offsetof(MeshVertex, position)));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, mstride,
                          reinterpret_cast<const void*>(offsetof(MeshVertex, texCode)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 2, GL_FLOAT, GL_FALSE, mstride,
                          reinterpret_cast<const void*>(offsetof(MeshVertex, uv)));
    glEnableVertexAttribArray(3);
    glVertexAttribPointer(3, 4, GL_UNSIGNED_BYTE, GL_TRUE, mstride,
                          reinterpret_cast<const void*>(offsetof(MeshVertex, color)));
    glBindVertexArray(0);

    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
        glBindTexture(GL_TEXTURE_2D, textureName(m_fallbackTexture));
    }
    glActiveTexture(GL_TEXTURE0);
    glBindVertexArray(0);

    m_postProgram = compileProgram(kPostVertexSrc, kPostFragmentSrc);
    m_postParamsLoc = glGetUniformLocation(m_postProgram, "u_Params");
    m_postPassLoc   = glGetUniformLocation(m_postProgram, "u_Pass");
    m_postFlipLoc   = glGetUniformLocation(m_postProgram, "u_FlipY");
    glUseProgram(m_postProgram);
    glUniform1i(glGetUniformLocation(m_postProgram, "uTex0"), 0);
    glUniform1i(glGetUniformLocation(m_postProgram, "uTex1"), 1);
    glGenVertexArrays(1, &m_postVao);
    invalidateStateCache();
}

void GLDevice::initProgram(ProgramState& program, const char* vertexSrc) {
    program.id = compileProgram(vertexSrc, kFragmentSrc);
    program.vpLocation = glGetUniformLocation(program.id, "u_VP");
    program.lightingLocation = glGetUniformLocation(program.id, "u_Lighting");
    glUseProgram(program.id);
    int samplers[RHI::kMaxBatchTextures];
    for (int i = 0; i < static_cast<int>(RHI::kMaxBatchTextures); ++i) samplers[i] = i;
    glUniform1iv(glGetUniformLocation(program.id, "u_Textures"),
                 static_cast<GLsizei>(RHI::kMaxBatchTextures), samplers);
}

GLDevice::ProgramState& GLDevice::programFor(ShaderHandle shader, bool mesh) {
    if (shader != kDefaultShader && m_shaderSlots.index(shader) < m_shaders.size() && m_shaders[m_shaderSlots.index(shader)]) {
        CustomShader& custom = *m_shaders[m_shaderSlots.index(shader)];
        return mesh ? custom.mesh : custom.quad;
    }
    return mesh ? m_meshProgram : m_quadProgram;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Kullanıcı shader'ları
// ═══════════════════════════════════════════════════════════════════════════
// Fragment kaynağı SPIRV-Cross'un GLSL 330 çıktısıdır: girişler varsayılan
// köşe aşamalarının çıkışlarıyla aynı adları taşır; ışık/parametre bloğu düz
// bir vec4 dizisine ("Lighting") açılmıştır. vertex() varsa köşe aşaması da
// SPIRV-Cross'tan gelir: VP push constant'ı "pc" yapısı olur (flipY GL'de 1).
ShaderHandle GLDevice::createShader(const ShaderDesc& desc, std::string& error) {
    if (!desc.glsl || !*desc.glsl) {
        error = "OpenGL için GLSL kaynağı yok";
        return kDefaultShader;
    }
    auto shader = std::make_unique<CustomShader>();
    for (const bool mesh : { false, true }) {
        ProgramState& program = mesh ? shader->mesh : shader->quad;
        const char* customVertex = desc.glslVertex[mesh ? 1 : 0];
        const bool hasCustomVertex = customVertex && *customVertex;
        program.id = compileProgram(hasCustomVertex ? customVertex : (mesh ? kMeshVertexSrc : kVertexSrc),
                                    desc.glsl, &error);
        if (!program.id) {
            if (shader->quad.id) glDeleteProgram(shader->quad.id);
            m_boundProgram = kUnknownGL;
            return kDefaultShader;
        }
        program.vpLocation = glGetUniformLocation(program.id, hasCustomVertex ? "pc.viewProjection" : "u_VP");
        program.lightingLocation = glGetUniformLocation(program.id, "Lighting");
        if (program.lightingLocation < 0)
            program.lightingLocation = glGetUniformLocation(program.id, "_me_L");
        program.lightingVec4s = static_cast<int>(sizeof(LightingUniforms) / sizeof(glm::vec4));
        glUseProgram(program.id);
        int samplers[RHI::kMaxBatchTextures];
        for (int i = 0; i < static_cast<int>(RHI::kMaxBatchTextures); ++i) samplers[i] = i;
        glUniform1iv(glGetUniformLocation(program.id, "u_Textures"),
                     static_cast<GLsizei>(RHI::kMaxBatchTextures), samplers);
        if (hasCustomVertex) {
            if (const GLint flip = glGetUniformLocation(program.id, "pc.flipY"); flip >= 0)
                glUniform1f(flip, 1.f);
        }
    }
    m_boundProgram = kUnknownGL;
    for (size_t i = 0; i < m_shaders.size(); ++i) {
        if (!m_shaders[i]) {
            m_shaders[i] = std::move(shader);
            return m_shaderSlots.create(i);
        }
    }
    m_shaders.push_back(std::move(shader));
    return m_shaderSlots.create(m_shaders.size()-1);
}

void GLDevice::destroyShader(ShaderHandle shader) {
    if (shader == kDefaultShader || m_shaderSlots.index(shader) >= m_shaders.size() || !m_shaders[m_shaderSlots.index(shader)]) return;
    // GL programı kullanımda olsa bile silinebilir: sürücü, uçuştaki çizimler
    // bitince bırakır.
    for (ProgramState* program : { &m_shaders[m_shaderSlots.index(shader)]->quad, &m_shaders[m_shaderSlots.index(shader)]->mesh })
        if (program->id) glDeleteProgram(program->id);
    m_shaders[m_shaderSlots.index(shader)].reset();
    m_shaderSlots.erase(shader);
    m_boundProgram = kUnknownGL;
}

void GLDevice::pointInstanceAttributes(size_t byteOffset) {
    const GLsizei stride = static_cast<GLsizei>(sizeof(QuadInstance));
    auto at = [byteOffset](size_t field) {
        return reinterpret_cast<const void*>(byteOffset + field);
    };
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, at(offsetof(QuadInstance, center)));
    glVertexAttribPointer(1, 1, GL_FLOAT, GL_FALSE, stride, at(offsetof(QuadInstance, texIndex)));
    glVertexAttribPointer(2, 4, GL_FLOAT, GL_FALSE, stride, at(offsetof(QuadInstance, axes)));
    glVertexAttribPointer(3, 4, GL_FLOAT, GL_FALSE, stride, at(offsetof(QuadInstance, uvRect)));
    for (GLuint i = 0; i < 4; ++i)
        glVertexAttribPointer(4 + i, 4, GL_UNSIGNED_BYTE, GL_TRUE, stride,
                              at(offsetof(QuadInstance, colors) + i * sizeof(std::uint32_t)));
}

void GLDevice::invalidateStateCache() const {
    for (unsigned int& tex : m_boundTex) tex = kUnknownGL;
    m_quadProgram.lightingValid = false;
    m_meshProgram.lightingValid = false;
    for (unsigned int& smp : m_boundSampler) smp = kUnknownGL;
    m_blendValid   = false;
    m_boundProgram = kUnknownGL;
    m_vaoBound     = false;
    m_quadProgram.vpValid = false;
    m_meshProgram.vpValid = false;
    for (const auto& custom : m_shaders) {
        if (!custom) continue;
        custom->quad.vpValid = custom->mesh.vpValid = false;
        custom->quad.lightingValid = custom->mesh.lightingValid = false;
    }
}

void GLDevice::destroyBatchResources() {
    for(size_t i=0;i<m_sprites.size();++i) destroySpriteBuffer(m_spriteSlots.handle(i));
    m_sprites.clear();
    for(const auto& fence:m_streamFences) glDeleteSync(static_cast<GLsync>(fence.first));
    m_streamFences.clear();m_streamCompleted=0;m_streamingDrawn=false;
    if (m_vao) { glDeleteVertexArrays(1, &m_vao); m_vao = 0; }
    if (m_vbo) { glDeleteBuffers(1, &m_vbo); m_vbo = 0; }
    if (m_ibo) { glDeleteBuffers(1, &m_ibo); m_ibo = 0; }
    if (m_fallbackTexture) {
        const auto fallback=m_fallbackTexture;m_fallbackTexture=0;destroyTexture(fallback);
    }
    for (ProgramState* program : { &m_quadProgram, &m_meshProgram }) {
        if (program->id) glDeleteProgram(program->id);
        *program = ProgramState{};
    }
    for (size_t i = 0; i < m_shaders.size(); ++i) destroyShader(m_shaderSlots.handle(i));
    m_shaders.clear();
    if (m_meshVao) { glDeleteVertexArrays(1, &m_meshVao); m_meshVao = 0; }
    if (m_meshVbo) { glDeleteBuffers(1, &m_meshVbo); m_meshVbo = 0; }
    if (m_meshIbo) { glDeleteBuffers(1, &m_meshIbo); m_meshIbo = 0; }
    if (m_postProgram) { glDeleteProgram(m_postProgram); m_postProgram = 0; }
    if (m_postVao) { glDeleteVertexArrays(1, &m_postVao); m_postVao = 0; }
    for (unsigned int& smp : m_samplers)
        if (smp) { glDeleteSamplers(1, &smp); smp = 0; }
    m_ringCapacity = 0;
    m_ringOffset   = 0;
    invalidateStateCache();
}

void GLDevice::shutdown() {
    invalidateResourceOwners();
    if (m_glContext) {
        if(!m_readbacks.empty()) glFinish(); // Device teardown, never the polling path.
        m_readbacks.clearAfterIdle([&](auto& job){releaseReadback(job);});
        for (RenderTarget& t : m_targets) {
            if (t.colorHandle) destroyTexture(t.colorHandle);
            if (t.depthRbo) glDeleteRenderbuffers(1, &t.depthRbo);
            if (t.fbo)      glDeleteFramebuffers(1, &t.fbo);
        }
        for (RetainedBuffer& rb : m_retained)
            if (rb.vbo) glDeleteBuffers(1, &rb.vbo);
        m_retained.clear();
        if (m_timerQueries[0]) glDeleteQueries(kTimerQueries, m_timerQueries);
        for (unsigned int& q : m_timerQueries) q = 0;
        m_timersSupported = false;
        destroyBatchResources();
        // The device owns even textures whose external wrappers were dropped.
        for(const auto& item:m_textureInfo) {
            const auto name=item.first;
            const auto handle=m_textureSlots.handle(name);
            if(handle) {notifyTextureReleased(handle);untrackTexture(handle);}
            glDeleteTextures(1,&name);
        }
        m_textureInfo.clear();
        SDL_GL_DeleteContext(m_glContext);
        m_glContext = nullptr;
    }
    m_targets.clear();
    m_window = nullptr;
    m_frameActive=false;
    m_retainedSlots.clear();m_spriteSlots.clear();m_targetSlots.clear();m_shaderSlots.clear();m_textureSlots.clear();
}

void GLDevice::onResize(int drawableWidth, int drawableHeight) {
    m_drawableWidth  = drawableWidth;
    m_drawableHeight = drawableHeight;
    if (m_currentTarget == kDefaultRenderTarget)
        glViewport(0, 0, drawableWidth, drawableHeight);
}

const char* GLDevice::presentationMode() const { return SDL_GL_GetSwapInterval() ? "display-synchronized" : "immediate"; }

bool GLDevice::beginFrame(bool present) {
    if (hasDeviceError()) return false;
    collectReadbacks();if(hasDeviceError()) return false;
    m_frameActive=true;
    startMeasuredFrame(present);
    collectStreamFences();
    // Kare arasında başka kod (ImGui, platform katmanı) GL durumuna
    // dokunmuş olabilir; önbelleğe güvenmeden yeniden bağla.
    invalidateStateCache();
    bindRenderTarget(kDefaultRenderTarget);
    if (gpuTimestampsEnabled() && m_timersSupported && !m_timerActive) {
        collectTimers();
        if (!m_timerPending[m_timerIndex]) {   // yuvanın önceki sonucu okunmadıysa bu kare ölçülmez
            glBeginQuery(GL_TIME_ELAPSED, m_timerQueries[m_timerIndex]);
            m_timerActive = true;
            m_timerSerial[m_timerIndex] = frameNumber();
        }
    }
    return true;
}

void GLDevice::collectTimers() {
    // En eski bekleyen sorgudan başlayarak hazır olanları okur.
    for (int k = 0; k < kTimerQueries; ++k) {
        const int slot = (m_timerIndex + k) % kTimerQueries;
        if (!m_timerPending[slot]) continue;
        GLint available = 0;
        glGetQueryObjectiv(m_timerQueries[slot], GL_QUERY_RESULT_AVAILABLE, &available);
        if (!available) break;
        GLuint64 nanoseconds = 0;
        glGetQueryObjectui64v(m_timerQueries[slot], GL_QUERY_RESULT, &nanoseconds);
        m_gpuFrameMs = static_cast<float>(static_cast<double>(nanoseconds) / 1.0e6);
        m_timerPending[slot] = false;
        completeMeasuredFrame(m_timerSerial[slot], m_gpuFrameMs);
    }
}

void GLDevice::endFrame() {
    if (m_timerActive) {
        glEndQuery(GL_TIME_ELAPSED);
        m_timerPending[m_timerIndex] = true;
        m_timerIndex = (m_timerIndex + 1) % kTimerQueries;
        m_timerActive = false;
    }
    // Swap'ten SONRA arka tampon içeriği tanımsızdır; yakalama önce yapılmalı.
    if (m_captureRequested) {
        m_captureRequested = false;
        if (!readRenderTarget(kDefaultRenderTarget, m_captureData,
                              m_captureWidth, m_captureHeight))
            m_captureData.clear();
    }
    if(m_streamingDrawn) {
        const auto fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
        if(fence) m_streamFences.emplace_back(fence,frameNumber());else deviceError();
        m_streamingDrawn=false;
        // Dropping an observation does not imply completion. A later fence
        // covers earlier work; buffers keep their conservative lastUse serial.
        if(m_streamFences.size()>32) {
            glDeleteSync(static_cast<GLsync>(m_streamFences.front().first));m_streamFences.pop_front();
        }
    }
    const auto submitStart = measurementStart();
    if (m_window && m_presentFrame) {
        SDL_GL_SwapWindow(m_window);
        m_frameCounters.presentMs = measurementElapsed(submitStart);
    } else {
        glFlush();
        m_frameCounters.submitMs = measurementElapsed(submitStart);
    }
    m_frameActive=false;
}

bool GLDevice::waitIdle() {
    glFinish();
    collectReadbacks();
    collectStreamFences();
    collectTimers();
    if (glGetError() != GL_NO_ERROR) deviceError();
    return !hasDeviceError();
}

bool GLDevice::fetchCapture(std::vector<unsigned char>& outRGBA,
                            int& outWidth, int& outHeight) {
    if (m_captureData.empty()) return false;
    outRGBA.swap(m_captureData);
    m_captureData.clear();
    outWidth = m_captureWidth;
    outHeight = m_captureHeight;
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Hedef / durum
// ═══════════════════════════════════════════════════════════════════════════
void GLDevice::bindRenderTarget(RenderTargetHandle target) {
    invalidateStateCache();
    glDisable(GL_SCISSOR_TEST);   // makas hedefe özgüdür
    m_currentTarget = target;
    if (target == kDefaultRenderTarget) {
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, m_drawableWidth, m_drawableHeight);
        return;
    }
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size() || m_targets[index].fbo == 0) {
        LOG_WARN("bindRenderTarget: geçersiz hedef " << target);
        m_currentTarget = kDefaultRenderTarget;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glViewport(0, 0, m_drawableWidth, m_drawableHeight);
        return;
    }
    const RenderTarget& t = m_targets[index];
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);
    glViewport(0, 0, t.width, t.height);
}

void GLDevice::clear(float r, float g, float b, float a) {
    glClearColor(r, g, b, a);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
}

void GLDevice::setViewport(int x, int y, int width, int height) {
    glViewport(x, y, width, height);
}

// GL'nin kendi düzeni de sol alt kökenlidir: çevirme gerekmez.
void GLDevice::setScissor(int x, int y, int width, int height) {
    int targetWidth = m_drawableWidth, targetHeight = m_drawableHeight;
    if (m_currentTarget != kDefaultRenderTarget) {
        const auto index = m_targetSlots.index(m_currentTarget);
        if (index < m_targets.size()) {
            targetWidth = m_targets[index].width;
            targetHeight = m_targets[index].height;
        }
    }
    const auto clipped = RHI::clippedScissor(x, y, width, height, targetWidth, targetHeight);
    glEnable(GL_SCISSOR_TEST);
    glScissor(clipped.x, clipped.y, clipped.width, clipped.height);
}

void GLDevice::clearScissor() { glDisable(GL_SCISSOR_TEST); }

// ═══════════════════════════════════════════════════════════════════════════
//  Doku
// ═══════════════════════════════════════════════════════════════════════════
TextureHandle GLDevice::createTexture(const TextureDesc& desc) {
    if (!m_glContext || !RHI::validTextureDesc(desc,maxTextureDimension(),maxBufferBytes())) return kInvalidTexture;
    unsigned int id = 0;
    glGenTextures(1, &id);
    if (id == 0) return kInvalidTexture;
    if(!specifyTexture(id,desc)) {glDeleteTextures(1,&id);return 0;}
    const auto handle=m_textureSlots.create(id);
    if(!handle) {glDeleteTextures(1,&id);m_textureInfo.erase(id);return 0;}
    trackTexture(handle,desc.width,desc.height,m_textureInfo[id].mips);
    return handle;
}

bool GLDevice::replaceTexture(TextureHandle texture, const TextureDesc& desc) {
    const auto name=textureName(texture);
    if (!name || !m_textureInfo.count(name)) return false;
    for(const auto& target:m_targets) if(target.fbo && target.colorHandle==texture) return false;
    const auto temporary=createTexture(desc);if(!temporary) return false;
    const auto replacement=textureName(temporary);m_textureSlots.erase(temporary);
    if(!m_textureSlots.remap(texture,replacement)) {
        glDeleteTextures(1,&replacement);m_textureInfo.erase(replacement);untrackTexture(temporary);return false;
    }
    notifyTextureReleased(texture);glDeleteTextures(1,&name);m_textureInfo.erase(name);
    moveTextureTracking(temporary,texture);invalidateStateCache();
    return true;
}

bool GLDevice::specifyTexture(unsigned int id, const TextureDesc& desc) {
    if(glGetError()!=GL_NO_ERROR) {deviceError();return false;}
    std::vector<std::uint8_t> expanded;const auto* pixels=RHI::rgbaTexturePixels(desc,expanded);

    GLint prevTexture = 0, prevAlignment = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlignment);
    glBindTexture(GL_TEXTURE_2D, id);
    // RGB satır genişliği 4 byte'a bölünmeyebilir; alignment=1 her kanal
    // sayısı için doğru ve taşınabilirdir.
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, desc.width, desc.height, 0,
                 GL_RGBA, GL_UNSIGNED_BYTE, pixels);

    const bool wantMips = desc.generateMipmaps &&
                          desc.filter == TextureFilter::LinearMipmap;
    if (wantMips) glGenerateMipmap(GL_TEXTURE_2D);

    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    switch (desc.filter) {
    case TextureFilter::Nearest:
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        break;
    case TextureFilter::Linear:
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        break;
    case TextureFilter::LinearMipmap:
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        wantMips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        break;
    }

    // Storage is always RGBA8, matching full RGBA8 updates on Metal/Vulkan.

    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlignment);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTexture));
    invalidateStateCache();
    const auto error=glGetError();if(error!=GL_NO_ERROR) {
        if(error!=GL_OUT_OF_MEMORY) deviceError();
        return false;
    }
    m_textureInfo[id] = { desc.filter, wantMips };
    return true;
}

void GLDevice::destroyTexture(TextureHandle texture) {
    const auto name=textureName(texture);
    if (name && texture != m_fallbackTexture) {
        notifyTextureReleased(texture);
        // Silinen doku bağlı olduğu unit'lerden düşer (0 olur) → önbellek bayat.
        glDeleteTextures(1, &name);
        m_textureInfo.erase(name);
        m_textureSlots.erase(texture);
        untrackTexture(texture);
        invalidateStateCache();
    }
}

void GLDevice::updateTexture(TextureHandle texture, const void* rgbaPixels) {
    int w = 0, h = 0;
    if (!rgbaPixels || !getTextureSize(texture, w, h)) return;
    GLint prevTexture = 0, prevAlignment = 4;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prevTexture);
    glGetIntegerv(GL_UNPACK_ALIGNMENT, &prevAlignment);
    glBindTexture(GL_TEXTURE_2D, textureName(texture));
    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, rgbaPixels);
    const auto info=m_textureInfo.find(textureName(texture));
    if(info!=m_textureInfo.end() && info->second.mips) glGenerateMipmap(GL_TEXTURE_2D);
    glPixelStorei(GL_UNPACK_ALIGNMENT, prevAlignment);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prevTexture));
    invalidateStateCache();
}

bool GLDevice::getTextureSize(TextureHandle texture, int& w, int& h) const {
    const auto name=textureName(texture);
    if (!name || glIsTexture(name) != GL_TRUE) return false;
    GLint pw = 0, ph = 0, prev = 0;
    glGetIntegerv(GL_TEXTURE_BINDING_2D, &prev);
    glBindTexture(GL_TEXTURE_2D, name);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_WIDTH,  &pw);
    glGetTexLevelParameteriv(GL_TEXTURE_2D, 0, GL_TEXTURE_HEIGHT, &ph);
    glBindTexture(GL_TEXTURE_2D, static_cast<GLuint>(prev));
    invalidateStateCache();
    w = pw; h = ph;
    return pw > 0 && ph > 0;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Offscreen render hedefi
// ═══════════════════════════════════════════════════════════════════════════
RenderTargetHandle GLDevice::createRenderTarget(int width, int height,
                                                RenderTargetFormat format) {
    if (!m_glContext || !RHI::validTargetDesc(width,height,format,maxTargetDimension())) return kDefaultRenderTarget;
    const bool hdr = format == RenderTargetFormat::RGBA16F;

    RenderTarget t;
    t.width = width;
    t.height = height;
    t.format = format;

    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    glGenFramebuffers(1, &t.fbo);
    glBindFramebuffer(GL_FRAMEBUFFER, t.fbo);

    glGenTextures(1, &t.colorTex);
    glBindTexture(GL_TEXTURE_2D, t.colorTex);
    glTexImage2D(GL_TEXTURE_2D, 0, hdr ? GL_RGBA16F : GL_RGBA8, width, height, 0,
                 GL_RGBA, hdr ? GL_HALF_FLOAT : GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                           GL_TEXTURE_2D, t.colorTex, 0);

    glGenRenderbuffers(1, &t.depthRbo);
    glBindRenderbuffer(GL_RENDERBUFFER, t.depthRbo);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_DEPTH24_STENCIL8, width, height);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT,
                              GL_RENDERBUFFER, t.depthRbo);

    const bool ok = glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    glBindTexture(GL_TEXTURE_2D, 0);
    glBindRenderbuffer(GL_RENDERBUFFER, 0);
    invalidateStateCache();   // aktif unit'in doku bağı değişti

    if (!ok) {
        LOG_ERROR("Framebuffer tamamlanamadı (" << width << "x" << height << ")");
        glDeleteTextures(1, &t.colorTex);
        glDeleteRenderbuffers(1, &t.depthRbo);
        glDeleteFramebuffers(1, &t.fbo);
        return kDefaultRenderTarget;
    }

    m_textureInfo[t.colorTex] = { TextureFilter::Linear, false };
    t.colorHandle=m_textureSlots.create(t.colorTex);
    if(!t.colorHandle) {
        m_textureInfo.erase(t.colorTex);
        glDeleteTextures(1,&t.colorTex);glDeleteRenderbuffers(1,&t.depthRbo);glDeleteFramebuffers(1,&t.fbo);
        return kDefaultRenderTarget;
    }

    // Boş bir yuva varsa yeniden kullan; yoksa listeyi büyüt.
    for (size_t i = 0; i < m_targets.size(); ++i) {
        if (m_targets[i].fbo == 0) {
            m_targets[i] = t;
            const auto handle=m_targetSlots.create(i);
            trackTarget(handle, width, height, format);
            return handle;
        }
    }
    m_targets.push_back(t);
    const auto handle=m_targetSlots.create(m_targets.size()-1);
    trackTarget(handle, width, height, format);
    return handle;
}

void GLDevice::destroyRenderTarget(RenderTargetHandle target) {
    if (target == kDefaultRenderTarget) return;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size()) return;
    RenderTarget& t = m_targets[index];
    invalidateStateCache();
    if (t.colorHandle) destroyTexture(t.colorHandle);
    if (t.depthRbo) glDeleteRenderbuffers(1, &t.depthRbo);
    if (t.fbo)      glDeleteFramebuffers(1, &t.fbo);
    t = RenderTarget{};
    m_targetSlots.erase(target);
    untrackTarget(target);
    if (m_currentTarget == target) bindRenderTarget(kDefaultRenderTarget);
}

bool GLDevice::targetSize(RenderTargetHandle target, int& width, int& height) const {
    if (target == kDefaultRenderTarget) {
        width = m_drawableWidth;
        height = m_drawableHeight;
        return width > 0 && height > 0;
    }
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size() || m_targets[index].fbo == 0) return false;
    width = m_targets[index].width;
    height = m_targets[index].height;
    return true;
}

TextureHandle GLDevice::renderTargetTexture(RenderTargetHandle target) const {
    if (target == kDefaultRenderTarget) return kInvalidTexture;
    const size_t index = m_targetSlots.index(target);
    if (index >= m_targets.size()) return kInvalidTexture;
    const auto handle=m_targets[index].colorHandle;
    return textureName(handle)?handle:kInvalidTexture;
}

bool GLDevice::readRenderTarget(RenderTargetHandle target,
                                std::vector<unsigned char>& outRGBA,
                                int& outWidth, int& outHeight) {
    int w = 0, h = 0;
    GLint prevFbo = 0;
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &prevFbo);

    if (target == kDefaultRenderTarget) {
        w = m_drawableWidth;
        h = m_drawableHeight;
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    } else {
        const size_t index = m_targetSlots.index(target);
        if (index >= m_targets.size() || m_targets[index].fbo == 0) return false;
        w = m_targets[index].width;
        h = m_targets[index].height;
        glBindFramebuffer(GL_FRAMEBUFFER, m_targets[index].fbo);
    }
    if (w <= 0 || h <= 0) return false;

    outRGBA.assign(static_cast<size_t>(w) * h * 4, 0);
    GLint prevAlignment = 4;
    glGetIntegerv(GL_PACK_ALIGNMENT, &prevAlignment);
    glPixelStorei(GL_PACK_ALIGNMENT, 1);
    // glReadPixels zaten satır 0'ı ALT satır olarak döndürür — RHI sözleşmesi.
    glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, outRGBA.data());
    glPixelStorei(GL_PACK_ALIGNMENT, prevAlignment);
    glBindFramebuffer(GL_FRAMEBUFFER, static_cast<GLuint>(prevFbo));
    invalidateStateCache();

    outWidth = w;
    outHeight = h;
    return true;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Çizim
// ═══════════════════════════════════════════════════════════════════════════
RHI::ReadbackCapabilities GLDevice::asyncReadbackCapabilities() const {
    return {bool(m_glContext) && !hasDeviceError() && m_readbacks.enabled(),false,false,false,m_readbacks.limits()};
}
void GLDevice::releaseReadback(AsyncReadback& job) {
    if(job.fence) glDeleteSync(static_cast<GLsync>(job.fence));
    if(job.buffer) glDeleteBuffers(1,&job.buffer);
    job={};
}
RHI::ReadbackState GLDevice::readbackState(const AsyncReadback& job) {
    if(!job.fence) return RHI::ReadbackState::Failed;
    const auto status=glClientWaitSync(static_cast<GLsync>(job.fence),0,0);
    if(status==GL_ALREADY_SIGNALED || status==GL_CONDITION_SATISFIED) return RHI::ReadbackState::Ready;
    if(status==GL_TIMEOUT_EXPIRED) return RHI::ReadbackState::Pending;
    deviceError();return RHI::ReadbackState::Failed;
}
RHI::ReadbackRequestResult GLDevice::enqueueReadback(RenderTargetHandle target,std::uint64_t maxBytes) {
    using Error=RHI::ReadbackError;
    if(!m_glContext || hasDeviceError()) return {0,Error::DeviceLost};
    if(m_frameActive) return {0,Error::InvalidState};
    const auto index=m_targetSlots.index(target);
    if(!target || index>=m_targets.size() || !m_targets[index].fbo) return {0,Error::InvalidTarget};
    const auto& source=m_targets[index];
    if(source.format!=RenderTargetFormat::RGBA8) return {0,Error::Unsupported};
    const auto layout=RHI::readbackLayout(source.width,source.height,1,maxBufferBytes());
    collectReadbacks();if(hasDeviceError()) return {0,Error::DeviceLost};
    const auto reserved=m_readbacks.reserve(layout,maxBytes);if(!reserved) return reserved;
    RHI::ReadbackReservation rollback(m_readbacks,reserved.handle,[&](auto& value){releaseReadback(value);});
    auto* entry=m_readbacks.get(reserved.handle);auto& job=entry->native;
    const auto abort=[&](Error error) {
        m_readbacks.fail(reserved.handle,error);
        m_readbacks.erase(reserved.handle,[&](auto& value){releaseReadback(value);});
        return RHI::ReadbackRequestResult{0,error};
    };
    // Pixel-pack state is externally mutable. Reset every row/skip parameter
    // before issuing a bounded PBO write, then restore both read FBOs' state.
    struct PackState {
        GLint framebuffer=0,buffer=0,alignment=4,rowLength=0,skipRows=0,skipPixels=0,swapBytes=0,lsbFirst=0;
        GLuint source=0;GLint sourceReadBuffer=GL_COLOR_ATTACHMENT0;
        PackState() {
            glGetIntegerv(GL_READ_FRAMEBUFFER_BINDING,&framebuffer);glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&buffer);
            glGetIntegerv(GL_PACK_ALIGNMENT,&alignment);glGetIntegerv(GL_PACK_ROW_LENGTH,&rowLength);
            glGetIntegerv(GL_PACK_SKIP_ROWS,&skipRows);glGetIntegerv(GL_PACK_SKIP_PIXELS,&skipPixels);
            glGetIntegerv(GL_PACK_SWAP_BYTES,&swapBytes);glGetIntegerv(GL_PACK_LSB_FIRST,&lsbFirst);
        }
        void bind(GLuint fbo) {
            source=fbo;glBindFramebuffer(GL_READ_FRAMEBUFFER,fbo);glGetIntegerv(GL_READ_BUFFER,&sourceReadBuffer);
            glReadBuffer(GL_COLOR_ATTACHMENT0);glPixelStorei(GL_PACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ROW_LENGTH,0);
            glPixelStorei(GL_PACK_SKIP_ROWS,0);glPixelStorei(GL_PACK_SKIP_PIXELS,0);
            glPixelStorei(GL_PACK_SWAP_BYTES,GL_FALSE);glPixelStorei(GL_PACK_LSB_FIRST,GL_FALSE);
        }
        ~PackState() {
            if(source) {glBindFramebuffer(GL_READ_FRAMEBUFFER,source);glReadBuffer(sourceReadBuffer);}
            glBindFramebuffer(GL_READ_FRAMEBUFFER,GLuint(framebuffer));glBindBuffer(GL_PIXEL_PACK_BUFFER,GLuint(buffer));
            glPixelStorei(GL_PACK_ALIGNMENT,alignment);glPixelStorei(GL_PACK_ROW_LENGTH,rowLength);
            glPixelStorei(GL_PACK_SKIP_ROWS,skipRows);glPixelStorei(GL_PACK_SKIP_PIXELS,skipPixels);
            glPixelStorei(GL_PACK_SWAP_BYTES,swapBytes);glPixelStorei(GL_PACK_LSB_FIRST,lsbFirst);
        }
    } state;
    glGenBuffers(1,&job.buffer);if(!job.buffer) return abort(Error::BackendFailure);
    glBindBuffer(GL_PIXEL_PACK_BUFFER,job.buffer);
    glBufferData(GL_PIXEL_PACK_BUFFER,GLsizeiptr(layout.storageBytes),nullptr,GL_STREAM_READ);
    GLint64 allocated=0;glGetBufferParameteri64v(GL_PIXEL_PACK_BUFFER,GL_BUFFER_SIZE,&allocated);
    if(glGetError()!=GL_NO_ERROR || allocated!=GLint64(layout.storageBytes)) return abort(Error::BackendFailure);
    state.bind(source.fbo);
    glReadPixels(0,0,layout.width,layout.height,GL_RGBA,GL_UNSIGNED_BYTE,nullptr);
    if(glGetError()!=GL_NO_ERROR) return abort(Error::BackendFailure);
    m_readbacks.submitted(reserved.handle);
    job.fence=glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE,0);
    if(!job.fence) {
        // The read was already queued. Retain its PBO until device teardown;
        // failure to create an observation fence is not GPU completion.
        entry->poisoned=true;m_readbacks.fail(reserved.handle,Error::BackendFailure);
        m_readbacks.abandon(reserved.handle,false);deviceError();glFlush();return {0,Error::BackendFailure};
    }
    glFlush();return reserved;
}
RHI::ReadbackPollResult GLDevice::pollReadback(RHI::ReadbackHandle handle,RHI::ReadbackData& output) {
    using State=RHI::ReadbackState;using Error=RHI::ReadbackError;
    auto* entry=m_readbacks.get(handle);if(!entry || entry->abandoned) return {};
    if(!m_glContext || hasDeviceError()) return {State::Failed,Error::DeviceLost};
    const auto status=readbackState(entry->native);
    if(status==State::Pending) return {State::Pending,Error::None};
    if(status!=State::Ready) {
        entry->poisoned=true;m_readbacks.fail(handle,Error::DeviceLost);m_readbacks.abandon(handle,false);
        return {State::Failed,Error::DeviceLost};
    }
    RHI::ReadbackData result;result.rgba.resize(std::size_t(entry->layout.outputBytes));
    GLint previous=0;glGetIntegerv(GL_PIXEL_PACK_BUFFER_BINDING,&previous);glBindBuffer(GL_PIXEL_PACK_BUFFER,entry->native.buffer);
    const auto* data=glMapBufferRange(GL_PIXEL_PACK_BUFFER,0,GLsizeiptr(entry->layout.storageBytes),GL_MAP_READ_BIT);
    bool copied=false;
    if(data) {std::memcpy(result.rgba.data(),data,result.rgba.size());copied=glUnmapBuffer(GL_PIXEL_PACK_BUFFER)==GL_TRUE;}
    glBindBuffer(GL_PIXEL_PACK_BUFFER,GLuint(previous));
    if(!copied) {
        m_readbacks.fail(handle,Error::BackendFailure);m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});
        return {State::Failed,Error::BackendFailure};
    }
    result.width=entry->layout.width;result.height=entry->layout.height;result.rowStride=std::size_t(entry->layout.rowStride);
    m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);},true);output=std::move(result);return {State::Ready,Error::None};
}
bool GLDevice::cancelReadback(RHI::ReadbackHandle handle) {
    if(!m_readbacks.abandon(handle)) return false;
    collectReadbacks();return true;
}
void GLDevice::collectReadbacks() {
    if(!m_glContext || hasDeviceError() || !m_readbacks.hasAbandoned()) return;
    auto& entries=m_readbacks.entries();
    for(auto it=entries.begin();it!=entries.end();) {
        const auto handle=it->first;auto& entry=(it++)->second;
        if(!entry.abandoned || entry.poisoned) continue;
        const auto state=readbackState(entry.native);
        if(state==RHI::ReadbackState::Ready) m_readbacks.erase(handle,[&](auto& job){releaseReadback(job);});
        else if(state==RHI::ReadbackState::Failed) {
            entry.poisoned=true;m_readbacks.fail(handle,RHI::ReadbackError::DeviceLost);break;
        }
    }
}

void GLDevice::submitBatch(const BatchDrawDesc& desc) {
    ++m_frameCounters.transientDraws;
    m_frameCounters.uploadBytes += desc.quadCount * sizeof(QuadInstance);
    if (desc.quadCount == 0 || !desc.instances || m_ringCapacity == 0) return;

    const size_t quadCount = desc.quadCount < m_maxQuadsPerBatch
                                 ? desc.quadCount : m_maxQuadsPerBatch;
    const size_t bytes = quadCount * sizeof(QuadInstance);

    if (!m_vaoBound) {
        glBindVertexArray(m_vao);
        m_vaoBound = true;
    }
    glBindBuffer(GL_ARRAY_BUFFER, m_vbo);

    // ── Halka buffer'a yükleme ──────────────────────────────────────────
    // Bölgeler yalnız ileriye doğru tüketilir; GPU'nun okuyor olabileceği bir
    // bölgeye bu depolama ömründe bir daha yazılmaz. Bu yüzden eşitlemesiz
    // (UNSYNCHRONIZED) map güvenlidir. Halka dolunca buffer orphan edilir:
    // sürücü yeni bir depolama verir, eskisi uçuştaki çizimler bitince bırakılır.
    if (m_ringOffset + bytes > m_ringCapacity) {
        ++m_frameCounters.bufferAllocations;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(m_ringCapacity),
                     nullptr, GL_STREAM_DRAW);
        m_ringOffset = 0;
    }
    void* dst = glMapBufferRange(GL_ARRAY_BUFFER,
                                 static_cast<GLintptr>(m_ringOffset),
                                 static_cast<GLsizeiptr>(bytes),
                                 GL_MAP_WRITE_BIT | GL_MAP_INVALIDATE_RANGE_BIT |
                                 GL_MAP_UNSYNCHRONIZED_BIT);
    if (dst) {
        std::memcpy(dst, desc.instances, bytes);
        glUnmapBuffer(GL_ARRAY_BUFFER);
    } else {
        // Map desteklenmezse (sürücü hatası) güvenli yol.
        glBufferSubData(GL_ARRAY_BUFFER, static_cast<GLintptr>(m_ringOffset),
                        static_cast<GLsizeiptr>(bytes), desc.instances);
    }
    pointInstanceAttributes(m_ringOffset);
    m_ringOffset += bytes;

    bindDrawState(programFor(desc.shader, false), desc.textures, desc.textureCount,
                  desc.samplers, desc.blend, desc.viewProjection, desc.lighting,
                  desc.lightingRevision);
    glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr,
                            static_cast<GLsizei>(quadCount));
}

void GLDevice::bindDrawState(ProgramState& program, const TextureHandle* textures,
                             size_t textureCount, const SamplerCode* samplers, BlendMode blend,
                             const glm::mat4& viewProjection,
                             const LightingUniforms* lighting, std::uint64_t revision) {
    // ── Dokular ─────────────────────────────────────────────────────────
    // Shader sampler array'ini statik olarak görebilir; kullanılmayan unit'ler
    // de geçerli bir dokuya bakmalı (macOS GL sürücüsü bunu şart koşar).
    // Yalnız değişen unit'ler yeniden bağlanır.
    bool unitChanged = false;
    for (size_t i = 0; i < RHI::kMaxBatchTextures; ++i) {
        const bool used = i < textureCount && textures[i] != kInvalidTexture;
        const TextureHandle tex = used ? textures[i] : m_fallbackTexture;
        // Örnekleme kodu 0 → dokunun kendi parametreleri (sampler nesnesi yok).
        const SamplerCode code = (used && samplers) ? samplers[i] : 0;
        const unsigned int smp = code ? samplerFor(tex, code) : 0u;
        if (m_boundSampler[i] != smp) {
            glBindSampler(static_cast<GLuint>(i), smp);
            m_boundSampler[i] = smp;
        }
        if (m_boundTex[i] == tex) continue;
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
        const auto name=textureName(tex);
        glBindTexture(GL_TEXTURE_2D, name?name:textureName(m_fallbackTexture));
        m_boundTex[i] = tex;
        unitChanged = true;
    }
    if (unitChanged) glActiveTexture(GL_TEXTURE0);

    if (!m_blendValid || m_blend != blend) {
        applyGLBlend(blend);
        m_blend      = blend;
        m_blendValid = true;
    }

    if (m_boundProgram != program.id) {
        glUseProgram(program.id);
        m_boundProgram = program.id;
    }
    if (program.vpLocation >= 0 &&
        (!program.vpValid ||
         std::memcmp(&program.lastVP, &viewProjection, sizeof(glm::mat4)) != 0)) {
        glUniformMatrix4fv(program.vpLocation, 1, GL_FALSE, glm::value_ptr(viewProjection));
        program.lastVP  = viewProjection;
        program.vpValid = true;
    }
    // Aydınlatma bloğu: içerik (revizyon) değişince yüklenir. nullptr → kapalı
    // (yalnız "açık" bayrağı sıfırlanır; ışık verisi okunmaz).
    const std::uint64_t key = lighting ? revision : 0;
    if (program.lightingLocation >= 0 && (!program.lightingValid || program.lightingKey != key || (lighting && !revision))) {
        if (lighting) {
            glUniform4fv(program.lightingLocation, program.lightingVec4s, &lighting->ambient.x);
        } else {
            static const LightingUniforms kUnlit{ { 1.f, 1.f, 1.f, 0.f }, { 0.f, 0.f, 0.f, 0.f }, {} };
            glUniform4fv(program.lightingLocation, 2, &kUnlit.ambient.x);
        }
        program.lightingKey   = key;
        program.lightingValid = !lighting || revision!=0;
    }

}

// ═══════════════════════════════════════════════════════════════════════════
//  Kalıcı instance tamponları
// ═══════════════════════════════════════════════════════════════════════════
InstanceBufferHandle GLDevice::createSpriteBuffer(const SpriteStreamUpdate& update) {
    SpriteBuffer sprite;
    glGenBuffers(1,&sprite.transforms); glGenBuffers(1,&sprite.appearances);
    if(!sprite.transforms || !sprite.appearances) { if(sprite.transforms) glDeleteBuffers(1,&sprite.transforms); if(sprite.appearances) glDeleteBuffers(1,&sprite.appearances); deviceError(); return 0; }
    size_t slot=0; while(slot<m_sprites.size() && m_sprites[slot].transforms) ++slot;
    if(slot==m_sprites.size()) m_sprites.push_back({});
    sprite.transformVersions.versions.push_back({sprite.transforms,0,0,0});
    sprite.appearanceVersions.versions.push_back({sprite.appearances,0,0,0});
    m_sprites[slot]=std::move(sprite);
    const InstanceRange full{0,update.count}; auto initial=update;
    initial.transformRanges=initial.appearanceRanges=&full;
    initial.transformRangeCount=initial.appearanceRangeCount=1;
    const auto handle=m_spriteSlots.create(slot);
    if(!handle) {
        for(auto name:{m_sprites[slot].transforms,m_sprites[slot].appearances}) glDeleteBuffers(1,&name);
        m_sprites[slot]=SpriteBuffer{};return 0;
    }
    updateSpriteBuffer(handle,initial);
    if(hasDeviceError()) {destroySpriteBuffer(handle);return 0;}
    return handle;
}
void GLDevice::updateSpriteBuffer(InstanceBufferHandle handle,const SpriteStreamUpdate& update) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    if(!sprite.transforms || !SpriteStreamHistory::validUpdate(update)) {deviceError();return;}
    const bool resized=sprite.count!=update.count;
    if(!sprite.history.record(update)) {deviceError();return;}
    auto upload=[&](SpriteBuffer::Stream& stream,const void* source,bool appearance,bool dirty) {
        auto& current=stream.versions[stream.current];
        if(!dirty && !resized) {current.revision=sprite.history.revision();return current.name;}
        auto changes=sprite.history.since(current.revision);
        const auto& ranges=appearance?changes.appearances:changes.transforms;
        size_t changed=0;for(const auto& range:ranges) changed+=range.count;
        const char* rangeMode=std::getenv("MYENGINE_GL_RANGE_UPLOADS");
        const bool partial=(!rangeMode || rangeMode[0]!='0') && !resized && update.count && changed<update.count/2;
        size_t index=stream.current;
        if(partial && (current.lastUse>m_streamCompleted || current.capacity<update.count)) {
            index=0;
            while(index<stream.versions.size() && (stream.versions[index].lastUse>m_streamCompleted || stream.versions[index].capacity<update.count)) ++index;
            if(index==stream.versions.size() && stream.versions.size()<3) {
                GLuint name=0;glGenBuffers(1,&name);
                if(!name) {deviceError();return current.name;}
                stream.versions.push_back({name,0,0,0});
            } else if(index==stream.versions.size()) index=stream.current;
        }
        stream.current=index;
        auto& version=stream.versions[index];glBindBuffer(GL_ARRAY_BUFFER,version.name);
        const bool orphan=!partial || version.lastUse>m_streamCompleted || version.capacity<update.count;
        std::uint64_t bytes=0;
        if(orphan) {
            glBufferData(GL_ARRAY_BUFFER,static_cast<GLsizeiptr>(std::max<size_t>(1,update.count)*32),source,GL_STREAM_DRAW);
            ++m_frameCounters.bufferAllocations;bytes=update.count*32;version.capacity=update.count;
        } else {
            auto missed=sprite.history.since(version.revision);
            for(const auto& range:appearance?missed.appearances:missed.transforms) {
                glBufferSubData(GL_ARRAY_BUFFER,static_cast<GLintptr>(range.first*32),static_cast<GLsizeiptr>(range.count*32),
                    static_cast<const unsigned char*>(source)+range.first*32);
                bytes+=range.count*32;
            }
        }
        if(partial) stream.versioned=true;
        version.revision=sprite.history.revision();version.lastUse=0;
        m_frameCounters.uploadBytes+=bytes;
        (appearance?m_frameCounters.appearanceBytes:m_frameCounters.transformBytes)+=bytes;
        return version.name;
    };
    const auto transform=upload(sprite.transformVersions,update.transforms,false,update.transformRangeCount!=0);
    const auto appearance=upload(sprite.appearanceVersions,update.appearances,true,update.appearanceRangeCount!=0);
    if(transform!=sprite.transforms || appearance!=sprite.appearances) sprite.attributeFirst=~size_t(0);
    sprite.transforms=transform;sprite.appearances=appearance;sprite.count=update.count;
}
void GLDevice::destroySpriteBuffer(InstanceBufferHandle handle) {
    if(!handle || m_spriteSlots.index(handle)>=m_sprites.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(handle)];
    for(auto* stream:{&sprite.transformVersions,&sprite.appearanceVersions})
        for(auto& version:stream->versions) if(version.name) glDeleteBuffers(1,&version.name);
    if(sprite.vao) glDeleteVertexArrays(1,&sprite.vao);
    sprite=SpriteBuffer{};
    m_spriteSlots.erase(handle);
}
void GLDevice::collectStreamFences() {
    while(!m_streamFences.empty()) {
        const auto sync=static_cast<GLsync>(m_streamFences.front().first);
        const auto result=glClientWaitSync(sync,0,0);
        if(result==GL_TIMEOUT_EXPIRED) break;
        if(result==GL_WAIT_FAILED) {deviceError();break;}
        m_streamCompleted=std::max(m_streamCompleted,m_streamFences.front().second);
        glDeleteSync(sync);m_streamFences.pop_front();
    }
}
void GLDevice::submitSpriteBuffer(const RetainedDrawDesc& desc) {
    if(!desc.buffer || m_spriteSlots.index(desc.buffer)>=m_sprites.size()) return;
    auto& sprite=m_sprites[m_spriteSlots.index(desc.buffer)];
    if(!sprite.transforms || !desc.count || desc.first>=sprite.count) return;
    if(!sprite.vao) {
        glGenVertexArrays(1,&sprite.vao);
        glBindVertexArray(sprite.vao);
        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER,m_ibo);
        for(GLuint loc=0;loc<8;++loc) {glEnableVertexAttribArray(loc);glVertexAttribDivisor(loc,1);}
    } else glBindVertexArray(sprite.vao);
    m_vaoBound=false;
    if(sprite.attributeFirst!=desc.first) {
    const size_t offset=desc.first*32;
    auto at=[&](size_t field){ return reinterpret_cast<const void*>(offset+field); };
    glBindBuffer(GL_ARRAY_BUFFER,sprite.transforms);
    glVertexAttribPointer(0,3,GL_FLOAT,GL_FALSE,32,at(0));
    glVertexAttribPointer(2,4,GL_FLOAT,GL_FALSE,32,at(16));
    glBindBuffer(GL_ARRAY_BUFFER,sprite.appearances);
    glVertexAttribPointer(1,1,GL_FLOAT,GL_FALSE,32,at(20));
    glVertexAttribPointer(3,4,GL_FLOAT,GL_FALSE,32,at(0));
    for(GLuint corner=0;corner<4;++corner) glVertexAttribPointer(4+corner,4,GL_UNSIGNED_BYTE,GL_TRUE,32,at(16));
        sprite.attributeFirst=desc.first;
    }
    bindDrawState(programFor(desc.shader,false),desc.textures,desc.textureCount,desc.samplers,desc.blend,
                  desc.viewProjection,desc.lighting,desc.lightingRevision);
    auto& transformVersion=sprite.transformVersions.versions[sprite.transformVersions.current];
    auto& appearanceVersion=sprite.appearanceVersions.versions[sprite.appearanceVersions.current];
    transformVersion.lastUse=appearanceVersion.lastUse=frameNumber();
    m_streamingDrawn|=sprite.transformVersions.versioned || sprite.appearanceVersions.versioned;
    glDrawElementsInstanced(GL_TRIANGLES,6,GL_UNSIGNED_INT,nullptr,static_cast<GLsizei>(std::min(desc.count,sprite.count-desc.first)));
    ++m_frameCounters.retainedDraws;
}

InstanceBufferHandle GLDevice::createInstanceBuffer(const QuadInstance* data, size_t count) {
    if(!RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) return 0;
    m_frameCounters.uploadBytes += data ? count * sizeof(QuadInstance) : 0;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok (tek öğelik yer ayrılır)
    RetainedBuffer rb;
    glGenBuffers(1, &rb.vbo);
    if (!rb.vbo) return kInvalidInstanceBuffer;
    glBindBuffer(GL_ARRAY_BUFFER, rb.vbo);
    ++m_frameCounters.bufferAllocations;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(count, 1) *
                                                          sizeof(QuadInstance)),
                 data, GL_STATIC_DRAW);
    rb.count = data ? count : 0;
    for (size_t i = 0; i < m_retained.size(); ++i) {
        if (m_retained[i].vbo == 0) {
            m_retained[i] = rb;
            return m_retainedSlots.create(i);
        }
    }
    m_retained.push_back(rb);
    return m_retainedSlots.create(m_retained.size()-1);
}

void GLDevice::updateInstanceBuffer(InstanceBufferHandle buffer, const QuadInstance* data,
                                    size_t count) {
    if(!RHI::bufferRangeFits(std::max<size_t>(count,1),sizeof(QuadInstance),maxBufferBytes())) {deviceError();return;}
    m_frameCounters.uploadBytes += data ? count * sizeof(QuadInstance) : 0;
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(buffer)];
    if (!rb.vbo) return;
    if (count == 0) data = nullptr;   // boş tampon: kopyalanacak öğe yok
    // Yeni depolama (orphan): uçuştaki çizimler eski veriyi okumayı sürdürür.
    glBindBuffer(GL_ARRAY_BUFFER, rb.vbo);
    ++m_frameCounters.bufferAllocations;
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(std::max<size_t>(count, 1) *
                                                          sizeof(QuadInstance)),
                 data, GL_STATIC_DRAW);
    rb.count = data ? count : 0;
}

void GLDevice::destroyInstanceBuffer(InstanceBufferHandle buffer) {
    if (buffer == kInvalidInstanceBuffer || m_retainedSlots.index(buffer) >= m_retained.size()) return;
    RetainedBuffer& rb = m_retained[m_retainedSlots.index(buffer)];
    if (rb.vbo) glDeleteBuffers(1, &rb.vbo);
    rb = RetainedBuffer{};
    m_retainedSlots.erase(buffer);
}

void GLDevice::submitRetained(const RetainedDrawDesc& desc) {
    ++m_frameCounters.retainedDraws;
    if (desc.buffer == kInvalidInstanceBuffer || m_retainedSlots.index(desc.buffer) >= m_retained.size()) return;
    const RetainedBuffer& rb = m_retained[m_retainedSlots.index(desc.buffer)];
    if (!rb.vbo || desc.count == 0 || desc.first >= rb.count) return;
    const size_t count = std::min(desc.count, rb.count - desc.first);

    if (!m_vaoBound) {
        glBindVertexArray(m_vao);
        m_vaoBound = true;
    }
    // Öznitelik işaretçileri bağlı tampona göre kaydedilir: kalıcı tamponu
    // bağlayıp işaretçileri ona yönlendir (sonraki batch halkaya geri döner).
    glBindBuffer(GL_ARRAY_BUFFER, rb.vbo);
    pointInstanceAttributes(desc.first * sizeof(QuadInstance));
    bindDrawState(programFor(desc.shader, false), desc.textures, desc.textureCount,
                  desc.samplers, desc.blend, desc.viewProjection, desc.lighting,
                  desc.lightingRevision);
    glDrawElementsInstanced(GL_TRIANGLES, 6, GL_UNSIGNED_INT, nullptr,
                            static_cast<GLsizei>(count));
}

// ═══════════════════════════════════════════════════════════════════════════
//  Mesh (üçgen listesi)
// ═══════════════════════════════════════════════════════════════════════════
void GLDevice::submitMesh(const MeshDrawDesc& desc) {
    if (!desc.vertices || !desc.indices || desc.vertexCount == 0 || desc.indexCount < 3) return;
    glBindVertexArray(m_meshVao);
    m_vaoBound = false;   // quad yolu kendi VAO'sunu yeniden bağlar
    // Akış tamponları: her çizimde yeni depolama (orphan) — uçuştaki çizimler
    // eski veriyi okumayı sürdürür.
    glBindBuffer(GL_ARRAY_BUFFER, m_meshVbo);
    m_frameCounters.bufferAllocations += 2;
    m_frameCounters.uploadBytes += desc.vertexCount * sizeof(MeshVertex) + desc.indexCount * sizeof(std::uint32_t);
    glBufferData(GL_ARRAY_BUFFER, static_cast<GLsizeiptr>(desc.vertexCount * sizeof(MeshVertex)),
                 desc.vertices, GL_STREAM_DRAW);
    glBufferData(GL_ELEMENT_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(desc.indexCount * sizeof(std::uint32_t)),
                 desc.indices, GL_STREAM_DRAW);
    bindDrawState(programFor(desc.shader, true), desc.textures, desc.textureCount,
                  desc.samplers, desc.blend, desc.viewProjection, desc.lighting,
                  desc.lightingRevision);
    glDrawElements(GL_TRIANGLES, static_cast<GLsizei>(desc.indexCount), GL_UNSIGNED_INT, nullptr);
}

// ═══════════════════════════════════════════════════════════════════════════
//  Tam ekran geçiş (post-processing)
// ═══════════════════════════════════════════════════════════════════════════
void GLDevice::drawFullscreen(const FullscreenDesc& desc) {
    if (!m_postProgram) return;
    glBindVertexArray(m_postVao);
    m_vaoBound = false;
    glUseProgram(m_postProgram);
    m_boundProgram = m_postProgram;

    for (int i = 0; i < 2; ++i) {
        const TextureHandle tex = desc.textures[i] ? desc.textures[i] : m_fallbackTexture;
        if (m_boundSampler[i] != 0) {
            glBindSampler(static_cast<GLuint>(i), 0);   // dokunun kendi (doğrusal) ayarı
            m_boundSampler[i] = 0;
        }
        if (m_boundTex[i] == tex) continue;
        glActiveTexture(GL_TEXTURE0 + static_cast<GLenum>(i));
        const auto name=textureName(tex);
        glBindTexture(GL_TEXTURE_2D, name?name:textureName(m_fallbackTexture));
        m_boundTex[i] = tex;
    }
    glActiveTexture(GL_TEXTURE0);

    if (desc.additive) {
        glEnable(GL_BLEND);
        glBlendEquation(GL_FUNC_ADD);
        glBlendFunc(GL_ONE, GL_ONE);
    } else {
        glDisable(GL_BLEND);
    }
    glUniform4fv(m_postParamsLoc, 4, &desc.params[0].x);
    glUniform1f(m_postPassLoc, static_cast<float>(desc.pass));
    glUniform1f(m_postFlipLoc, 1.f);   // GL'de satır düzeni zaten doğal
    glDrawArrays(GL_TRIANGLES, 0, 3);

    glEnable(GL_BLEND);
    m_blendValid = false;   // batch yolu kendi karışımını yeniden kurar
}

// Örnekleme kodu için GL sampler nesnesi (tembel oluşturulur, önbellekli).
// Sampler nesnesi bağlı olduğu unit'te dokunun kendi parametrelerini ezer.
unsigned int GLDevice::samplerFor(TextureHandle texture, SamplerCode code) {
    TextureFilter own = TextureFilter::LinearMipmap;
    bool mips = false;
    const auto it = m_textureInfo.find(textureName(texture));
    if (it != m_textureInfo.end()) { own = it->second.filter; mips = it->second.mips; }
    const TextureFilter filter = resolveSamplerFilter(code, own);
    const TextureWrap   wrap   = samplerWrapOf(code);
    const size_t index = (static_cast<size_t>(filter) * 3 + static_cast<size_t>(wrap)) * 2 +
                         (mips ? 1 : 0);
    if (index >= kSamplerSlots) return 0;
    unsigned int& smp = m_samplers[index];
    if (smp) return smp;

    glGenSamplers(1, &smp);
    GLint minFilter = GL_NEAREST, magFilter = GL_NEAREST;
    switch (filter) {
    case TextureFilter::Nearest:
        break;
    case TextureFilter::Linear:
        minFilter = mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
        magFilter = GL_LINEAR;
        break;
    case TextureFilter::LinearMipmap:
        minFilter = mips ? GL_LINEAR_MIPMAP_LINEAR : GL_LINEAR;
        magFilter = GL_NEAREST;
        break;
    }
    glSamplerParameteri(smp, GL_TEXTURE_MIN_FILTER, minFilter);
    glSamplerParameteri(smp, GL_TEXTURE_MAG_FILTER, magFilter);
    glSamplerParameteri(smp, GL_TEXTURE_WRAP_S, glWrapFor(wrap));
    glSamplerParameteri(smp, GL_TEXTURE_WRAP_T, glWrapFor(wrap));
    return smp;
}

// ═══════════════════════════════════════════════════════════════════════════
//  Yerel erişim (editörün arayüz arka ucu)
// ═══════════════════════════════════════════════════════════════════════════
NativeDeviceInfo GLDevice::nativeInfo() const {
    NativeDeviceInfo info;
    info.backend = RenderBackend::OpenGL;
    info.window = m_window;
    info.glContext = m_glContext;
    return info;
}

bool GLDevice::beginNativePass(NativePass&) {
    // GL'de pass yok: pencere çerçeve tamponu bağlı olsun yeter.
    if (m_currentTarget != kDefaultRenderTarget) bindRenderTarget(kDefaultRenderTarget);
    return true;
}

bool GLDevice::nativeTexture(TextureHandle texture, NativeTexture& out) const {
    const auto name=textureName(texture);
    if (!name) return false;
    out = NativeTexture{};
    out.handle = name;
    return true;
}
