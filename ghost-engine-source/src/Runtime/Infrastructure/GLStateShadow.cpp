#include "Infrastructure/GLStateShadow.h"
#include "Contexts/Services/FrameTiming.h"
#include "Contexts/Services/LogService.h"

#include <glad/glad.h>

#include <array>
#include <cstdlib>
#include <cstring>
#include <map>
#include <string>
#include <tuple>
#include <unordered_map>
#include <vector>

namespace
{
    enum class Mode
    {
        // Answers from what it knows.
        Answer,
        // Answers from what it knows and asks the driver too, logging a difference.
        Check,
        // Passes everything through, counting the questions.
        Off
    };

    Mode g_mode = Mode::Answer;
    bool g_isInstalled = false;
    // True on the one thread whose context is shadowed.
    thread_local bool t_isShadowed = false;

    bool IsShadowed()
    {
        return t_isShadowed && g_mode != Mode::Off;
    }

    // A question that went to the driver, counted as FrameTiming's state read.
    void CountAsked()
    {
        if (t_isShadowed)
        {
            FrameTiming::CountStateRead();
        }
    }

    // --- The driver's own entry points --------------------------------------

    struct Driver
    {
        PFNGLGETINTEGERVPROC getIntegerv = nullptr;
        PFNGLGETFLOATVPROC getFloatv = nullptr;
        PFNGLGETBOOLEANVPROC getBooleanv = nullptr;
        PFNGLISENABLEDPROC isEnabled = nullptr;
        PFNGLENABLEPROC enable = nullptr;
        PFNGLDISABLEPROC disable = nullptr;
        PFNGLENABLEIPROC enablei = nullptr;
        PFNGLDISABLEIPROC disablei = nullptr;
        PFNGLBINDFRAMEBUFFERPROC bindFramebuffer = nullptr;
        PFNGLDELETEFRAMEBUFFERSPROC deleteFramebuffers = nullptr;
        PFNGLUSEPROGRAMPROC useProgram = nullptr;
        PFNGLBINDVERTEXARRAYPROC bindVertexArray = nullptr;
        PFNGLDELETEVERTEXARRAYSPROC deleteVertexArrays = nullptr;
        PFNGLBINDRENDERBUFFERPROC bindRenderbuffer = nullptr;
        PFNGLDELETERENDERBUFFERSPROC deleteRenderbuffers = nullptr;
        PFNGLACTIVETEXTUREPROC activeTexture = nullptr;
        PFNGLBINDTEXTUREPROC bindTexture = nullptr;
        PFNGLDELETETEXTURESPROC deleteTextures = nullptr;
        PFNGLBINDTEXTURESPROC bindTextures = nullptr;
        PFNGLBINDTEXTUREUNITPROC bindTextureUnit = nullptr;
        PFNGLBINDBUFFERPROC bindBuffer = nullptr;
        PFNGLDELETEBUFFERSPROC deleteBuffers = nullptr;
        PFNGLVIEWPORTPROC viewport = nullptr;
        PFNGLSCISSORPROC scissor = nullptr;
        PFNGLCLEARCOLORPROC clearColor = nullptr;
        PFNGLCLEARPROC clear = nullptr;
        PFNGLCLEARBUFFERFVPROC clearBufferfv = nullptr;
        PFNGLDEPTHMASKPROC depthMask = nullptr;
        PFNGLCOLORMASKPROC colorMask = nullptr;
        PFNGLDEPTHFUNCPROC depthFunc = nullptr;
        PFNGLBLENDFUNCPROC blendFunc = nullptr;
        PFNGLBLENDFUNCSEPARATEPROC blendFuncSeparate = nullptr;
        PFNGLBLENDEQUATIONPROC blendEquation = nullptr;
        PFNGLBLENDEQUATIONSEPARATEPROC blendEquationSeparate = nullptr;
        PFNGLPIXELSTOREIPROC pixelStorei = nullptr;
        PFNGLGETUNIFORMLOCATIONPROC getUniformLocation = nullptr;
        PFNGLLINKPROGRAMPROC linkProgram = nullptr;
        PFNGLDELETEPROGRAMPROC deleteProgram = nullptr;
        PFNGLPROGRAMBINARYPROC programBinary = nullptr;
        PFNGLCHECKFRAMEBUFFERSTATUSPROC checkFramebufferStatus = nullptr;
        PFNGLGETFRAMEBUFFERATTACHMENTPARAMETERIVPROC getFramebufferAttachmentParameteriv = nullptr;
        PFNGLGETRENDERBUFFERPARAMETERIVPROC getRenderbufferParameteriv = nullptr;
        PFNGLFRAMEBUFFERTEXTURE2DPROC framebufferTexture2D = nullptr;
        PFNGLFRAMEBUFFERTEXTUREPROC framebufferTexture = nullptr;
        PFNGLFRAMEBUFFERTEXTURELAYERPROC framebufferTextureLayer = nullptr;
        PFNGLFRAMEBUFFERRENDERBUFFERPROC framebufferRenderbuffer = nullptr;
        PFNGLDRAWBUFFERPROC drawBuffer = nullptr;
        PFNGLDRAWBUFFERSPROC drawBuffers = nullptr;
        PFNGLREADBUFFERPROC readBuffer = nullptr;
        PFNGLTEXIMAGE2DPROC texImage2D = nullptr;
        PFNGLTEXIMAGE3DPROC texImage3D = nullptr;
        PFNGLTEXIMAGE2DMULTISAMPLEPROC texImage2DMultisample = nullptr;
        PFNGLTEXSTORAGE2DPROC texStorage2D = nullptr;
        PFNGLTEXSTORAGE3DPROC texStorage3D = nullptr;
        PFNGLTEXSTORAGE2DMULTISAMPLEPROC texStorage2DMultisample = nullptr;
        PFNGLRENDERBUFFERSTORAGEPROC renderbufferStorage = nullptr;
        PFNGLRENDERBUFFERSTORAGEMULTISAMPLEPROC renderbufferStorageMultisample = nullptr;
        PFNGLUNIFORM1FPROC uniform1f = nullptr;
        PFNGLUNIFORM2FPROC uniform2f = nullptr;
        PFNGLUNIFORM3FPROC uniform3f = nullptr;
        PFNGLUNIFORM4FPROC uniform4f = nullptr;
        PFNGLUNIFORM1IPROC uniform1i = nullptr;
        PFNGLUNIFORM2IPROC uniform2i = nullptr;
        PFNGLUNIFORM3IPROC uniform3i = nullptr;
        PFNGLUNIFORM4IPROC uniform4i = nullptr;
        PFNGLUNIFORM1UIPROC uniform1ui = nullptr;
        PFNGLUNIFORM1FVPROC uniform1fv = nullptr;
        PFNGLUNIFORM2FVPROC uniform2fv = nullptr;
        PFNGLUNIFORM3FVPROC uniform3fv = nullptr;
        PFNGLUNIFORM4FVPROC uniform4fv = nullptr;
        PFNGLUNIFORM1IVPROC uniform1iv = nullptr;
        PFNGLUNIFORM4UIVPROC uniform4uiv = nullptr;
        PFNGLUNIFORMMATRIX2FVPROC uniformMatrix2fv = nullptr;
        PFNGLUNIFORMMATRIX3FVPROC uniformMatrix3fv = nullptr;
        PFNGLUNIFORMMATRIX4FVPROC uniformMatrix4fv = nullptr;
    };

    Driver g_driver;

    // --- What is known ------------------------------------------------------

    // Up to four integers the GL answers for one name, once known.
    struct Integers
    {
        bool isKnown = false;
        int count = 1;
        std::array<GLint, 4> values{};
    };

    // The texture targets whose binding a unit keeps here.
    constexpr std::array<GLenum, 5> kTextureTargets = {GL_TEXTURE_2D, GL_TEXTURE_2D_MULTISAMPLE, GL_TEXTURE_2D_ARRAY,
                                                       GL_TEXTURE_3D, GL_TEXTURE_CUBE_MAP};
    constexpr std::array<GLenum, 5> kTextureBindingNames = {
        GL_TEXTURE_BINDING_2D, GL_TEXTURE_BINDING_2D_MULTISAMPLE, GL_TEXTURE_BINDING_2D_ARRAY, GL_TEXTURE_BINDING_3D,
        GL_TEXTURE_BINDING_CUBE_MAP};

    // Values that never change while the context lives.
    bool IsConstant(GLenum name)
    {
        switch (name)
        {
            case GL_MAJOR_VERSION:
            case GL_MINOR_VERSION:
            case GL_MAX_SAMPLES:
            case GL_MAX_TEXTURE_SIZE:
            case GL_MAX_TEXTURE_IMAGE_UNITS:
            case GL_MAX_VERTEX_TEXTURE_IMAGE_UNITS:
            case GL_MAX_COMBINED_TEXTURE_IMAGE_UNITS:
            case GL_MAX_COLOR_ATTACHMENTS:
            case GL_MAX_DRAW_BUFFERS:
            case GL_MAX_UNIFORM_BLOCK_SIZE:
                return true;
            default:
                return false;
        }
    }

    struct Epochs
    {
        long long storage = 0;
        long long attachments = 0;

        bool operator==(const Epochs& other) const
        {
            return storage == other.storage && attachments == other.attachments;
        }
    };

    struct State
    {
        Integers drawFramebuffer;
        Integers readFramebuffer;
        Integers program;
        Integers vertexArray;
        Integers renderbuffer;
        Integers activeTexture;
        Integers arrayBuffer;
        Integers pixelPackBuffer;
        Integers pixelUnpackBuffer;
        Integers depthFunction;
        Integers blendSourceRgb;
        Integers blendDestinationRgb;
        Integers blendSourceAlpha;
        Integers blendDestinationAlpha;
        Integers blendEquationRgb;
        Integers blendEquationAlpha;
        Integers packAlignment;
        Integers unpackAlignment;
        Integers viewport;
        Integers scissorBox;

        bool isClearColorKnown = false;
        std::array<GLfloat, 4> clearColor{};
        bool isDepthMaskKnown = false;
        GLboolean depthMask = GL_TRUE;
        bool isColorMaskKnown = false;
        std::array<GLboolean, 4> colorMask{};

        // By cap, once set or asked.
        std::unordered_map<GLenum, GLboolean> capabilities;
        // By unit (GL_TEXTURE0 + index), one per kTextureTargets.
        std::vector<std::array<Integers, kTextureTargets.size()>> textureUnits;
        std::unordered_map<GLenum, GLint> constants;
        std::unordered_map<GLuint, std::unordered_map<std::string, GLint>> uniformLocations;
        // The values of the watched programs' uniforms by location, and those
        // of the program in use where it is one of them (null otherwise), so
        // a uniform given to any other costs one comparison.
        std::unordered_map<GLuint, std::unordered_map<GLint, GLStateShadow::UniformValue>> watchedUniforms;
        std::unordered_map<GLint, GLStateShadow::UniformValue>* watchedInUse = nullptr;

        // What a framebuffer's attachments decide: its completeness, an
        // attachment's object, a renderbuffer's samples. Each kept with the
        // epochs it was asked in: the storage epoch, which a texture's or a
        // renderbuffer's storage or a deletion steps, and the framebuffer's
        // own, which a change to one of its attachments steps (a shadow
        // map's cascades are attached anew every frame).
        long long storageEpoch = 0;
        std::unordered_map<GLuint, long long> attachmentEpochs;
        std::unordered_map<GLuint, std::pair<Epochs, GLenum>> completeFramebuffers;
        std::map<std::tuple<GLuint, GLenum, GLenum>, std::pair<Epochs, GLint>> attachmentParameters;
        std::map<std::pair<GLuint, GLenum>, std::pair<long long, GLint>> renderbufferParameters;

        State()
        {
            viewport.count = 4;
            scissorBox.count = 4;
        }
    };

    State g_state;

    // --- The check ----------------------------------------------------------

    int g_differencesLogged = 0;
    constexpr int kMostDifferencesLogged = 40;

    void LogDifference(const std::string& what)
    {
        if (g_differencesLogged >= kMostDifferencesLogged)
        {
            return;
        }
        ++g_differencesLogged;
        LogService::Error("[GLStateShadow] The shadow answered otherwise than the driver: " + what);
    }

    void CheckIntegers(GLenum name, const GLint* answered, int count)
    {
        if (g_mode != Mode::Check)
        {
            return;
        }
        std::array<GLint, 16> driver{};
        g_driver.getIntegerv(name, driver.data());
        for (int index = 0; index < count; ++index)
        {
            if (driver[static_cast<size_t>(index)] != answered[index])
            {
                LogDifference("glGetIntegerv(0x" + std::to_string(name) + ")[" + std::to_string(index) + "] " +
                              std::to_string(answered[index]) + ", the driver " +
                              std::to_string(driver[static_cast<size_t>(index)]));
                return;
            }
        }
    }

    // --- Looking up what is kept -------------------------------------------

    int TextureTargetIndex(GLenum target)
    {
        for (size_t index = 0; index < kTextureTargets.size(); ++index)
        {
            if (kTextureTargets[index] == target)
            {
                return static_cast<int>(index);
            }
        }
        return -1;
    }

    int TextureBindingIndex(GLenum name)
    {
        for (size_t index = 0; index < kTextureBindingNames.size(); ++index)
        {
            if (kTextureBindingNames[index] == name)
            {
                return static_cast<int>(index);
            }
        }
        return -1;
    }

    // Asks the driver for what a slot holds, once.
    void Learn(GLenum name, Integers& slot)
    {
        if (!slot.isKnown)
        {
            CountAsked();
            g_driver.getIntegerv(name, slot.values.data());
            slot.isKnown = true;
        }
    }

    GLint ActiveUnitIndex()
    {
        Learn(GL_ACTIVE_TEXTURE, g_state.activeTexture);
        return g_state.activeTexture.values[0] - GL_TEXTURE0;
    }

    std::array<Integers, kTextureTargets.size()>& Unit(GLint unitIndex)
    {
        if (unitIndex >= static_cast<GLint>(g_state.textureUnits.size()))
        {
            g_state.textureUnits.resize(static_cast<size_t>(unitIndex) + 1);
        }
        return g_state.textureUnits[static_cast<size_t>(unitIndex)];
    }

    // The slot a name is kept in, or null for one not kept.
    Integers* SlotFor(GLenum name)
    {
        switch (name)
        {
            case GL_DRAW_FRAMEBUFFER_BINDING:
                return &g_state.drawFramebuffer;
            case GL_READ_FRAMEBUFFER_BINDING:
                return &g_state.readFramebuffer;
            case GL_CURRENT_PROGRAM:
                return &g_state.program;
            case GL_VERTEX_ARRAY_BINDING:
                return &g_state.vertexArray;
            case GL_RENDERBUFFER_BINDING:
                return &g_state.renderbuffer;
            case GL_ACTIVE_TEXTURE:
                return &g_state.activeTexture;
            case GL_ARRAY_BUFFER_BINDING:
                return &g_state.arrayBuffer;
            case GL_PIXEL_PACK_BUFFER_BINDING:
                return &g_state.pixelPackBuffer;
            case GL_PIXEL_UNPACK_BUFFER_BINDING:
                return &g_state.pixelUnpackBuffer;
            case GL_DEPTH_FUNC:
                return &g_state.depthFunction;
            case GL_BLEND_SRC_RGB:
                return &g_state.blendSourceRgb;
            case GL_BLEND_DST_RGB:
                return &g_state.blendDestinationRgb;
            case GL_BLEND_SRC_ALPHA:
                return &g_state.blendSourceAlpha;
            case GL_BLEND_DST_ALPHA:
                return &g_state.blendDestinationAlpha;
            case GL_BLEND_EQUATION_RGB:
                return &g_state.blendEquationRgb;
            case GL_BLEND_EQUATION_ALPHA:
                return &g_state.blendEquationAlpha;
            case GL_PACK_ALIGNMENT:
                return &g_state.packAlignment;
            case GL_UNPACK_ALIGNMENT:
                return &g_state.unpackAlignment;
            case GL_VIEWPORT:
                return &g_state.viewport;
            case GL_SCISSOR_BOX:
                return &g_state.scissorBox;
            default:
                break;
        }
        int textureIndex = TextureBindingIndex(name);
        if (textureIndex >= 0)
        {
            return &Unit(ActiveUnitIndex())[static_cast<size_t>(textureIndex)];
        }
        return nullptr;
    }

    void Set(Integers& slot, GLint value)
    {
        slot.isKnown = true;
        slot.values[0] = value;
    }

    // The framebuffer a target reads or draws, learnt if not known.
    GLuint BoundFramebuffer(GLenum target)
    {
        if (target == GL_READ_FRAMEBUFFER)
        {
            Learn(GL_READ_FRAMEBUFFER_BINDING, g_state.readFramebuffer);
            return static_cast<GLuint>(g_state.readFramebuffer.values[0]);
        }
        Learn(GL_DRAW_FRAMEBUFFER_BINDING, g_state.drawFramebuffer);
        return static_cast<GLuint>(g_state.drawFramebuffer.values[0]);
    }

    void StepStorageEpoch()
    {
        if (t_isShadowed)
        {
            ++g_state.storageEpoch;
        }
    }

    // What an attachment point was last given: how it was attached and to
    // what. Attaching the same again changes nothing (LightTarget attaches
    // its host's buffers anew every frame).
    struct Attachment
    {
        int how = 0;
        GLenum textureTarget = 0;
        GLuint object = 0;
        GLint level = 0;
        GLint layer = 0;

        bool operator==(const Attachment& other) const
        {
            return how == other.how && textureTarget == other.textureTarget && object == other.object &&
                   level == other.level && layer == other.layer;
        }
    };

    std::map<std::pair<GLuint, GLenum>, Attachment> g_attachments;

    // An attachment of the framebuffer bound to `target` was given
    // `attachment`: its epoch steps when that is a change.
    void Attach(GLenum target, GLenum point, const Attachment& attachment)
    {
        if (!t_isShadowed)
        {
            return;
        }
        GLuint framebuffer = BoundFramebuffer(target);
        auto key = std::make_pair(framebuffer, point);
        auto found = g_attachments.find(key);
        if (found != g_attachments.end() && found->second == attachment)
        {
            return;
        }
        g_attachments[key] = attachment;
        ++g_state.attachmentEpochs[framebuffer];
    }

    Epochs EpochsOf(GLuint framebuffer)
    {
        Epochs epochs;
        epochs.storage = g_state.storageEpoch;
        auto found = g_state.attachmentEpochs.find(framebuffer);
        epochs.attachments = (found == g_state.attachmentEpochs.end()) ? 0 : found->second;
        return epochs;
    }

    // --- The questions ------------------------------------------------------

    void APIENTRY ShadowGetIntegerv(GLenum name, GLint* data)
    {
        if (!IsShadowed())
        {
            CountAsked();
            g_driver.getIntegerv(name, data);
            return;
        }
        if (name == GL_FRAMEBUFFER_BINDING)
        {
            name = GL_DRAW_FRAMEBUFFER_BINDING;
        }
        if (Integers* slot = SlotFor(name))
        {
            Learn(name, *slot);
            std::memcpy(data, slot->values.data(), sizeof(GLint) * static_cast<size_t>(slot->count));
            CheckIntegers(name, data, slot->count);
            return;
        }
        if (IsConstant(name))
        {
            auto found = g_state.constants.find(name);
            if (found == g_state.constants.end())
            {
                CountAsked();
                GLint value = 0;
                g_driver.getIntegerv(name, &value);
                found = g_state.constants.emplace(name, value).first;
            }
            data[0] = found->second;
            return;
        }
        if (name == GL_SAMPLES)
        {
            // The drawn framebuffer's, kept for the epoch like its attachments.
            GLuint framebuffer = BoundFramebuffer(GL_DRAW_FRAMEBUFFER);
            auto key = std::make_tuple(framebuffer, static_cast<GLenum>(0), name);
            auto found = g_state.attachmentParameters.find(key);
            if (found == g_state.attachmentParameters.end() || !(found->second.first == EpochsOf(framebuffer)))
            {
                CountAsked();
                GLint value = 0;
                g_driver.getIntegerv(name, &value);
                g_state.attachmentParameters[key] = {EpochsOf(framebuffer), value};
                data[0] = value;
                return;
            }
            data[0] = found->second.second;
            CheckIntegers(name, data, 1);
            return;
        }
        CountAsked();
        g_driver.getIntegerv(name, data);
    }

    void APIENTRY ShadowGetFloatv(GLenum name, GLfloat* data)
    {
        if (!IsShadowed() || name != GL_COLOR_CLEAR_VALUE)
        {
            CountAsked();
            g_driver.getFloatv(name, data);
            return;
        }
        if (!g_state.isClearColorKnown)
        {
            CountAsked();
            g_driver.getFloatv(name, g_state.clearColor.data());
            g_state.isClearColorKnown = true;
        }
        std::memcpy(data, g_state.clearColor.data(), sizeof(GLfloat) * 4);
        if (g_mode == Mode::Check)
        {
            std::array<GLfloat, 4> driver{};
            g_driver.getFloatv(name, driver.data());
            if (driver != g_state.clearColor)
            {
                LogDifference("GL_COLOR_CLEAR_VALUE");
            }
        }
    }

    void APIENTRY ShadowGetBooleanv(GLenum name, GLboolean* data)
    {
        if (!IsShadowed() || (name != GL_DEPTH_WRITEMASK && name != GL_COLOR_WRITEMASK))
        {
            CountAsked();
            g_driver.getBooleanv(name, data);
            return;
        }
        if (name == GL_DEPTH_WRITEMASK)
        {
            if (!g_state.isDepthMaskKnown)
            {
                CountAsked();
                g_driver.getBooleanv(name, &g_state.depthMask);
                g_state.isDepthMaskKnown = true;
            }
            data[0] = g_state.depthMask;
        }
        else
        {
            if (!g_state.isColorMaskKnown)
            {
                CountAsked();
                g_driver.getBooleanv(name, g_state.colorMask.data());
                g_state.isColorMaskKnown = true;
            }
            std::memcpy(data, g_state.colorMask.data(), sizeof(GLboolean) * 4);
        }
        if (g_mode == Mode::Check)
        {
            std::array<GLboolean, 4> driver{};
            g_driver.getBooleanv(name, driver.data());
            int count = (name == GL_DEPTH_WRITEMASK) ? 1 : 4;
            if (std::memcmp(driver.data(), data, static_cast<size_t>(count)) != 0)
            {
                LogDifference(name == GL_DEPTH_WRITEMASK ? "GL_DEPTH_WRITEMASK" : "GL_COLOR_WRITEMASK");
            }
        }
    }

    GLboolean APIENTRY ShadowIsEnabled(GLenum capability)
    {
        if (!IsShadowed())
        {
            CountAsked();
            return g_driver.isEnabled(capability);
        }
        auto found = g_state.capabilities.find(capability);
        if (found == g_state.capabilities.end())
        {
            CountAsked();
            found = g_state.capabilities.emplace(capability, g_driver.isEnabled(capability)).first;
        }
        if (g_mode == Mode::Check && g_driver.isEnabled(capability) != found->second)
        {
            LogDifference("glIsEnabled(0x" + std::to_string(capability) + ")");
        }
        return found->second;
    }

    GLint APIENTRY ShadowGetUniformLocation(GLuint program, const GLchar* name)
    {
        if (!IsShadowed())
        {
            CountAsked();
            return g_driver.getUniformLocation(program, name);
        }
        auto& locations = g_state.uniformLocations[program];
        auto found = locations.find(name);
        if (found == locations.end())
        {
            CountAsked();
            found = locations.emplace(name, g_driver.getUniformLocation(program, name)).first;
        }
        if (g_mode == Mode::Check && g_driver.getUniformLocation(program, name) != found->second)
        {
            LogDifference(std::string("glGetUniformLocation(") + name + ")");
        }
        return found->second;
    }

    GLenum APIENTRY ShadowCheckFramebufferStatus(GLenum target)
    {
        if (!IsShadowed())
        {
            CountAsked();
            return g_driver.checkFramebufferStatus(target);
        }
        GLuint framebuffer = BoundFramebuffer(target);
        auto found = g_state.completeFramebuffers.find(framebuffer);
        if (framebuffer != 0 && found != g_state.completeFramebuffers.end() &&
            found->second.first == EpochsOf(framebuffer))
        {
            if (g_mode == Mode::Check && g_driver.checkFramebufferStatus(target) != found->second.second)
            {
                LogDifference("glCheckFramebufferStatus of " + std::to_string(framebuffer));
            }
            return found->second.second;
        }
        CountAsked();
        GLenum status = g_driver.checkFramebufferStatus(target);
        // Only a complete one is kept: whatever made one incomplete is
        // usually mended at once, and asked about again.
        if (framebuffer != 0 && status == GL_FRAMEBUFFER_COMPLETE)
        {
            g_state.completeFramebuffers[framebuffer] = {EpochsOf(framebuffer), status};
        }
        return status;
    }

    void APIENTRY ShadowGetFramebufferAttachmentParameteriv(GLenum target, GLenum attachment, GLenum name,
                                                            GLint* parameters)
    {
        GLuint framebuffer = IsShadowed() ? BoundFramebuffer(target) : 0;
        if (framebuffer == 0)
        {
            CountAsked();
            g_driver.getFramebufferAttachmentParameteriv(target, attachment, name, parameters);
            return;
        }
        auto key = std::make_tuple(framebuffer, attachment, name);
        auto found = g_state.attachmentParameters.find(key);
        if (found == g_state.attachmentParameters.end() || !(found->second.first == EpochsOf(framebuffer)))
        {
            CountAsked();
            g_driver.getFramebufferAttachmentParameteriv(target, attachment, name, parameters);
            g_state.attachmentParameters[key] = {EpochsOf(framebuffer), parameters[0]};
            return;
        }
        parameters[0] = found->second.second;
        if (g_mode == Mode::Check)
        {
            GLint driver = 0;
            g_driver.getFramebufferAttachmentParameteriv(target, attachment, name, &driver);
            if (driver != parameters[0])
            {
                LogDifference("glGetFramebufferAttachmentParameteriv of " + std::to_string(framebuffer));
            }
        }
    }

    void APIENTRY ShadowGetRenderbufferParameteriv(GLenum target, GLenum name, GLint* parameters)
    {
        if (!IsShadowed())
        {
            CountAsked();
            g_driver.getRenderbufferParameteriv(target, name, parameters);
            return;
        }
        Learn(GL_RENDERBUFFER_BINDING, g_state.renderbuffer);
        GLuint renderbuffer = static_cast<GLuint>(g_state.renderbuffer.values[0]);
        auto key = std::make_pair(renderbuffer, name);
        auto found = g_state.renderbufferParameters.find(key);
        if (renderbuffer == 0 || found == g_state.renderbufferParameters.end() ||
            found->second.first != g_state.storageEpoch)
        {
            CountAsked();
            g_driver.getRenderbufferParameteriv(target, name, parameters);
            if (renderbuffer != 0)
            {
                g_state.renderbufferParameters[key] = {g_state.storageEpoch, parameters[0]};
            }
            return;
        }
        parameters[0] = found->second.second;
        if (g_mode == Mode::Check)
        {
            GLint driver = 0;
            g_driver.getRenderbufferParameteriv(target, name, &driver);
            if (driver != parameters[0])
            {
                LogDifference("glGetRenderbufferParameteriv of " + std::to_string(renderbuffer));
            }
        }
    }

    // --- What sets what is kept ---------------------------------------------

    void APIENTRY ShadowEnable(GLenum capability)
    {
        g_driver.enable(capability);
        if (t_isShadowed)
        {
            g_state.capabilities[capability] = GL_TRUE;
        }
    }

    void APIENTRY ShadowDisable(GLenum capability)
    {
        g_driver.disable(capability);
        if (t_isShadowed)
        {
            g_state.capabilities[capability] = GL_FALSE;
        }
    }

    // One buffer's switch: what glIsEnabled answers for the cap is the first's,
    // so the cap is asked again.
    void APIENTRY ShadowEnablei(GLenum capability, GLuint index)
    {
        g_driver.enablei(capability, index);
        if (t_isShadowed)
        {
            g_state.capabilities.erase(capability);
        }
    }

    void APIENTRY ShadowDisablei(GLenum capability, GLuint index)
    {
        g_driver.disablei(capability, index);
        if (t_isShadowed)
        {
            g_state.capabilities.erase(capability);
        }
    }

    void APIENTRY ShadowBindFramebuffer(GLenum target, GLuint framebuffer)
    {
        g_driver.bindFramebuffer(target, framebuffer);
        if (!t_isShadowed)
        {
            return;
        }
        if (target == GL_FRAMEBUFFER || target == GL_DRAW_FRAMEBUFFER)
        {
            Set(g_state.drawFramebuffer, static_cast<GLint>(framebuffer));
        }
        if (target == GL_FRAMEBUFFER || target == GL_READ_FRAMEBUFFER)
        {
            Set(g_state.readFramebuffer, static_cast<GLint>(framebuffer));
        }
    }

    // A deleted name that was bound is unbound, as the GL does it.
    void Unbind(Integers& slot, GLsizei count, const GLuint* names)
    {
        if (!slot.isKnown)
        {
            return;
        }
        for (GLsizei index = 0; index < count; ++index)
        {
            if (names[index] != 0 && static_cast<GLint>(names[index]) == slot.values[0])
            {
                slot.values[0] = 0;
            }
        }
    }

    void APIENTRY ShadowDeleteFramebuffers(GLsizei count, const GLuint* framebuffers)
    {
        g_driver.deleteFramebuffers(count, framebuffers);
        if (t_isShadowed)
        {
            Unbind(g_state.drawFramebuffer, count, framebuffers);
            Unbind(g_state.readFramebuffer, count, framebuffers);
            for (GLsizei index = 0; index < count; ++index)
            {
                for (auto attachment = g_attachments.begin(); attachment != g_attachments.end();)
                {
                    if (attachment->first.first == framebuffers[index])
                    {
                        attachment = g_attachments.erase(attachment);
                    }
                    else
                    {
                        ++attachment;
                    }
                }
            }
            StepStorageEpoch();
        }
    }

    void NoteWatchedInUse()
    {
        g_state.watchedInUse = nullptr;
        if (!g_state.program.isKnown)
        {
            return;
        }
        auto watched = g_state.watchedUniforms.find(static_cast<GLuint>(g_state.program.values[0]));
        if (watched != g_state.watchedUniforms.end())
        {
            g_state.watchedInUse = &watched->second;
        }
    }

    // Keeps what the program in use was just given, where it is watched.
    void KeepUniform(GLint location, GLStateShadow::UniformValue::Type type, int components, GLsizei count,
                     const void* words)
    {
        if (!t_isShadowed || g_state.watchedInUse == nullptr || location < 0 || count <= 0)
        {
            return;
        }
        GLStateShadow::UniformValue& kept = (*g_state.watchedInUse)[location];
        kept.type = type;
        kept.components = components;
        kept.count = static_cast<int>(count);
        kept.words.resize(static_cast<size_t>(components) * static_cast<size_t>(count));
        std::memcpy(kept.words.data(), words, kept.words.size() * sizeof(std::uint32_t));
    }

    void APIENTRY ShadowUniform1f(GLint location, GLfloat x)
    {
        g_driver.uniform1f(location, x);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 1, 1, &x);
    }

    void APIENTRY ShadowUniform2f(GLint location, GLfloat x, GLfloat y)
    {
        g_driver.uniform2f(location, x, y);
        const GLfloat values[2] = {x, y};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 2, 1, values);
    }

    void APIENTRY ShadowUniform3f(GLint location, GLfloat x, GLfloat y, GLfloat z)
    {
        g_driver.uniform3f(location, x, y, z);
        const GLfloat values[3] = {x, y, z};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 3, 1, values);
    }

    void APIENTRY ShadowUniform4f(GLint location, GLfloat x, GLfloat y, GLfloat z, GLfloat w)
    {
        g_driver.uniform4f(location, x, y, z, w);
        const GLfloat values[4] = {x, y, z, w};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 4, 1, values);
    }

    void APIENTRY ShadowUniform1i(GLint location, GLint x)
    {
        g_driver.uniform1i(location, x);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Integer, 1, 1, &x);
    }

    void APIENTRY ShadowUniform2i(GLint location, GLint x, GLint y)
    {
        g_driver.uniform2i(location, x, y);
        const GLint values[2] = {x, y};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Integer, 2, 1, values);
    }

    void APIENTRY ShadowUniform3i(GLint location, GLint x, GLint y, GLint z)
    {
        g_driver.uniform3i(location, x, y, z);
        const GLint values[3] = {x, y, z};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Integer, 3, 1, values);
    }

    void APIENTRY ShadowUniform4i(GLint location, GLint x, GLint y, GLint z, GLint w)
    {
        g_driver.uniform4i(location, x, y, z, w);
        const GLint values[4] = {x, y, z, w};
        KeepUniform(location, GLStateShadow::UniformValue::Type::Integer, 4, 1, values);
    }

    void APIENTRY ShadowUniform1ui(GLint location, GLuint x)
    {
        g_driver.uniform1ui(location, x);
        KeepUniform(location, GLStateShadow::UniformValue::Type::UnsignedInteger, 1, 1, &x);
    }

    void APIENTRY ShadowUniform1fv(GLint location, GLsizei count, const GLfloat* values)
    {
        g_driver.uniform1fv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 1, count, values);
    }

    void APIENTRY ShadowUniform2fv(GLint location, GLsizei count, const GLfloat* values)
    {
        g_driver.uniform2fv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 2, count, values);
    }

    void APIENTRY ShadowUniform3fv(GLint location, GLsizei count, const GLfloat* values)
    {
        g_driver.uniform3fv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 3, count, values);
    }

    void APIENTRY ShadowUniform4fv(GLint location, GLsizei count, const GLfloat* values)
    {
        g_driver.uniform4fv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Float, 4, count, values);
    }

    void APIENTRY ShadowUniform1iv(GLint location, GLsizei count, const GLint* values)
    {
        g_driver.uniform1iv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Integer, 1, count, values);
    }

    void APIENTRY ShadowUniform4uiv(GLint location, GLsizei count, const GLuint* values)
    {
        g_driver.uniform4uiv(location, count, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::UnsignedInteger, 4, count, values);
    }

    // No caller hands a matrix by its rows, so `isTransposed` is not kept: one
    // that did would be told apart by GHOST_GL_SHADOW=check.
    void APIENTRY ShadowUniformMatrix2fv(GLint location, GLsizei count, GLboolean isTransposed, const GLfloat* values)
    {
        g_driver.uniformMatrix2fv(location, count, isTransposed, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Matrix, 4, count, values);
    }

    void APIENTRY ShadowUniformMatrix3fv(GLint location, GLsizei count, GLboolean isTransposed, const GLfloat* values)
    {
        g_driver.uniformMatrix3fv(location, count, isTransposed, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Matrix, 9, count, values);
    }

    void APIENTRY ShadowUniformMatrix4fv(GLint location, GLsizei count, GLboolean isTransposed, const GLfloat* values)
    {
        g_driver.uniformMatrix4fv(location, count, isTransposed, values);
        KeepUniform(location, GLStateShadow::UniformValue::Type::Matrix, 16, count, values);
    }

    void APIENTRY ShadowUseProgram(GLuint program)
    {
        g_driver.useProgram(program);
        if (t_isShadowed)
        {
            Set(g_state.program, static_cast<GLint>(program));
            NoteWatchedInUse();
        }
    }

    void APIENTRY ShadowBindVertexArray(GLuint vertexArray)
    {
        g_driver.bindVertexArray(vertexArray);
        if (t_isShadowed)
        {
            Set(g_state.vertexArray, static_cast<GLint>(vertexArray));
        }
    }

    void APIENTRY ShadowDeleteVertexArrays(GLsizei count, const GLuint* vertexArrays)
    {
        g_driver.deleteVertexArrays(count, vertexArrays);
        if (t_isShadowed)
        {
            Unbind(g_state.vertexArray, count, vertexArrays);
        }
    }

    void APIENTRY ShadowBindRenderbuffer(GLenum target, GLuint renderbuffer)
    {
        g_driver.bindRenderbuffer(target, renderbuffer);
        if (t_isShadowed && target == GL_RENDERBUFFER)
        {
            Set(g_state.renderbuffer, static_cast<GLint>(renderbuffer));
        }
    }

    void APIENTRY ShadowDeleteRenderbuffers(GLsizei count, const GLuint* renderbuffers)
    {
        g_driver.deleteRenderbuffers(count, renderbuffers);
        if (t_isShadowed)
        {
            Unbind(g_state.renderbuffer, count, renderbuffers);
            StepStorageEpoch();
        }
    }

    void APIENTRY ShadowActiveTexture(GLenum unit)
    {
        g_driver.activeTexture(unit);
        if (t_isShadowed)
        {
            Set(g_state.activeTexture, static_cast<GLint>(unit));
        }
    }

    void APIENTRY ShadowBindTexture(GLenum target, GLuint texture)
    {
        g_driver.bindTexture(target, texture);
        if (!t_isShadowed)
        {
            return;
        }
        int targetIndex = TextureTargetIndex(target);
        if (targetIndex >= 0)
        {
            Set(Unit(ActiveUnitIndex())[static_cast<size_t>(targetIndex)], static_cast<GLint>(texture));
        }
    }

    void APIENTRY ShadowDeleteTextures(GLsizei count, const GLuint* textures)
    {
        g_driver.deleteTextures(count, textures);
        if (!t_isShadowed)
        {
            return;
        }
        for (auto& unit : g_state.textureUnits)
        {
            for (Integers& binding : unit)
            {
                Unbind(binding, count, textures);
            }
        }
        StepStorageEpoch();
    }

    // Binds several units at once: what they hold is asked again.
    void ForgetTextureBindings()
    {
        if (t_isShadowed)
        {
            g_state.textureUnits.clear();
        }
    }

    void APIENTRY ShadowBindTextures(GLuint first, GLsizei count, const GLuint* textures)
    {
        g_driver.bindTextures(first, count, textures);
        ForgetTextureBindings();
    }

    void APIENTRY ShadowBindTextureUnit(GLuint unit, GLuint texture)
    {
        g_driver.bindTextureUnit(unit, texture);
        ForgetTextureBindings();
    }

    Integers* BufferSlotFor(GLenum target)
    {
        switch (target)
        {
            case GL_ARRAY_BUFFER:
                return &g_state.arrayBuffer;
            case GL_PIXEL_PACK_BUFFER:
                return &g_state.pixelPackBuffer;
            case GL_PIXEL_UNPACK_BUFFER:
                return &g_state.pixelUnpackBuffer;
            default:
                return nullptr;
        }
    }

    void APIENTRY ShadowBindBuffer(GLenum target, GLuint buffer)
    {
        g_driver.bindBuffer(target, buffer);
        if (!t_isShadowed)
        {
            return;
        }
        if (Integers* slot = BufferSlotFor(target))
        {
            Set(*slot, static_cast<GLint>(buffer));
        }
    }

    void APIENTRY ShadowDeleteBuffers(GLsizei count, const GLuint* buffers)
    {
        g_driver.deleteBuffers(count, buffers);
        if (t_isShadowed)
        {
            Unbind(g_state.arrayBuffer, count, buffers);
            Unbind(g_state.pixelPackBuffer, count, buffers);
            Unbind(g_state.pixelUnpackBuffer, count, buffers);
        }
    }

    void SetFour(Integers& slot, GLint first, GLint second, GLint third, GLint fourth)
    {
        slot.isKnown = true;
        slot.values = {first, second, third, fourth};
    }

    void APIENTRY ShadowViewport(GLint x, GLint y, GLsizei width, GLsizei height)
    {
        g_driver.viewport(x, y, width, height);
        if (t_isShadowed)
        {
            SetFour(g_state.viewport, x, y, width, height);
        }
    }

    void APIENTRY ShadowScissor(GLint x, GLint y, GLsizei width, GLsizei height)
    {
        g_driver.scissor(x, y, width, height);
        if (t_isShadowed)
        {
            SetFour(g_state.scissorBox, x, y, width, height);
        }
    }

    // A clear on the main thread, with the program in use put aside for it
    // while no vertex array is bound. NVIDIA's driver readies the program for
    // the next draw as it clears, and with no array to read from it compiles
    // the vertex stage again for a draw nobody makes: 0.6 to 0.9 s of a
    // game's first picture each for the shadow map's program and the object
    // program (2026-12-24). Nothing else sees it: the program is in use again
    // after.
    template <typename Clear>
    void ClearWithProgramAside(Clear clear)
    {
        const bool isAside = t_isShadowed && g_state.program.isKnown && g_state.program.values[0] != 0 &&
                             g_state.vertexArray.isKnown && g_state.vertexArray.values[0] == 0;
        if (isAside)
        {
            g_driver.useProgram(0);
        }
        clear();
        if (isAside)
        {
            g_driver.useProgram(static_cast<GLuint>(g_state.program.values[0]));
        }
    }

    void APIENTRY ShadowClear(GLbitfield mask)
    {
        ClearWithProgramAside(
            [mask]()
            {
                g_driver.clear(mask);
            });
    }

    void APIENTRY ShadowClearBufferfv(GLenum buffer, GLint drawBuffer, const GLfloat* value)
    {
        ClearWithProgramAside(
            [buffer, drawBuffer, value]()
            {
                g_driver.clearBufferfv(buffer, drawBuffer, value);
            });
    }

    void APIENTRY ShadowClearColor(GLfloat red, GLfloat green, GLfloat blue, GLfloat alpha)
    {
        g_driver.clearColor(red, green, blue, alpha);
        if (t_isShadowed)
        {
            // The GL keeps them clamped to 0 to 1 (a float buffer's clear is
            // not clamped, but what glGet answers is), so they are asked once.
            g_state.isClearColorKnown = red >= 0.0f && red <= 1.0f && green >= 0.0f && green <= 1.0f &&
                                        blue >= 0.0f && blue <= 1.0f && alpha >= 0.0f && alpha <= 1.0f;
            g_state.clearColor = {red, green, blue, alpha};
        }
    }

    void APIENTRY ShadowDepthMask(GLboolean flag)
    {
        g_driver.depthMask(flag);
        if (t_isShadowed)
        {
            g_state.isDepthMaskKnown = true;
            g_state.depthMask = flag ? GL_TRUE : GL_FALSE;
        }
    }

    void APIENTRY ShadowColorMask(GLboolean red, GLboolean green, GLboolean blue, GLboolean alpha)
    {
        g_driver.colorMask(red, green, blue, alpha);
        if (t_isShadowed)
        {
            g_state.isColorMaskKnown = true;
            g_state.colorMask = {static_cast<GLboolean>(red ? GL_TRUE : GL_FALSE),
                                 static_cast<GLboolean>(green ? GL_TRUE : GL_FALSE),
                                 static_cast<GLboolean>(blue ? GL_TRUE : GL_FALSE),
                                 static_cast<GLboolean>(alpha ? GL_TRUE : GL_FALSE)};
        }
    }

    void APIENTRY ShadowDepthFunc(GLenum function)
    {
        g_driver.depthFunc(function);
        if (t_isShadowed)
        {
            Set(g_state.depthFunction, static_cast<GLint>(function));
        }
    }

    void APIENTRY ShadowBlendFunc(GLenum source, GLenum destination)
    {
        g_driver.blendFunc(source, destination);
        if (t_isShadowed)
        {
            Set(g_state.blendSourceRgb, static_cast<GLint>(source));
            Set(g_state.blendSourceAlpha, static_cast<GLint>(source));
            Set(g_state.blendDestinationRgb, static_cast<GLint>(destination));
            Set(g_state.blendDestinationAlpha, static_cast<GLint>(destination));
        }
    }

    void APIENTRY ShadowBlendFuncSeparate(GLenum sourceRgb, GLenum destinationRgb, GLenum sourceAlpha,
                                          GLenum destinationAlpha)
    {
        g_driver.blendFuncSeparate(sourceRgb, destinationRgb, sourceAlpha, destinationAlpha);
        if (t_isShadowed)
        {
            Set(g_state.blendSourceRgb, static_cast<GLint>(sourceRgb));
            Set(g_state.blendDestinationRgb, static_cast<GLint>(destinationRgb));
            Set(g_state.blendSourceAlpha, static_cast<GLint>(sourceAlpha));
            Set(g_state.blendDestinationAlpha, static_cast<GLint>(destinationAlpha));
        }
    }

    void APIENTRY ShadowBlendEquation(GLenum mode)
    {
        g_driver.blendEquation(mode);
        if (t_isShadowed)
        {
            Set(g_state.blendEquationRgb, static_cast<GLint>(mode));
            Set(g_state.blendEquationAlpha, static_cast<GLint>(mode));
        }
    }

    void APIENTRY ShadowBlendEquationSeparate(GLenum modeRgb, GLenum modeAlpha)
    {
        g_driver.blendEquationSeparate(modeRgb, modeAlpha);
        if (t_isShadowed)
        {
            Set(g_state.blendEquationRgb, static_cast<GLint>(modeRgb));
            Set(g_state.blendEquationAlpha, static_cast<GLint>(modeAlpha));
        }
    }

    void APIENTRY ShadowPixelStorei(GLenum name, GLint value)
    {
        g_driver.pixelStorei(name, value);
        if (!t_isShadowed)
        {
            return;
        }
        if (name == GL_PACK_ALIGNMENT)
        {
            Set(g_state.packAlignment, value);
        }
        else if (name == GL_UNPACK_ALIGNMENT)
        {
            Set(g_state.unpackAlignment, value);
        }
    }

    void ForgetUniformLocations(GLuint program)
    {
        if (t_isShadowed)
        {
            g_state.uniformLocations.erase(program);
            if (g_state.watchedUniforms.erase(program) > 0)
            {
                NoteWatchedInUse();
            }
        }
    }

    void APIENTRY ShadowLinkProgram(GLuint program)
    {
        g_driver.linkProgram(program);
        ForgetUniformLocations(program);
    }

    void APIENTRY ShadowDeleteProgram(GLuint program)
    {
        g_driver.deleteProgram(program);
        ForgetUniformLocations(program);
    }

    void APIENTRY ShadowProgramBinary(GLuint program, GLenum format, const void* binary, GLsizei length)
    {
        g_driver.programBinary(program, format, binary, length);
        ForgetUniformLocations(program);
    }

    // What changes a framebuffer's attachments or the storage behind them.
    void APIENTRY ShadowFramebufferTexture2D(GLenum target, GLenum attachment, GLenum textureTarget, GLuint texture,
                                             GLint level)
    {
        g_driver.framebufferTexture2D(target, attachment, textureTarget, texture, level);
        Attach(target, attachment, Attachment{1, textureTarget, texture, level, 0});
    }

    void APIENTRY ShadowFramebufferTexture(GLenum target, GLenum attachment, GLuint texture, GLint level)
    {
        g_driver.framebufferTexture(target, attachment, texture, level);
        Attach(target, attachment, Attachment{2, 0, texture, level, 0});
    }

    void APIENTRY ShadowFramebufferTextureLayer(GLenum target, GLenum attachment, GLuint texture, GLint level,
                                                GLint layer)
    {
        g_driver.framebufferTextureLayer(target, attachment, texture, level, layer);
        Attach(target, attachment, Attachment{3, 0, texture, level, layer});
    }

    void APIENTRY ShadowFramebufferRenderbuffer(GLenum target, GLenum attachment, GLenum renderbufferTarget,
                                                GLuint renderbuffer)
    {
        g_driver.framebufferRenderbuffer(target, attachment, renderbufferTarget, renderbuffer);
        Attach(target, attachment, Attachment{4, renderbufferTarget, renderbuffer, 0, 0});
    }

    void APIENTRY ShadowDrawBuffer(GLenum buffer)
    {
        g_driver.drawBuffer(buffer);
    }

    void APIENTRY ShadowDrawBuffers(GLsizei count, const GLenum* buffers)
    {
        g_driver.drawBuffers(count, buffers);
    }

    void APIENTRY ShadowReadBuffer(GLenum buffer)
    {
        g_driver.readBuffer(buffer);
    }

    void APIENTRY ShadowTexImage2D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height,
                                   GLint border, GLenum format, GLenum type, const void* pixels)
    {
        g_driver.texImage2D(target, level, internalFormat, width, height, border, format, type, pixels);
        StepStorageEpoch();
    }

    void APIENTRY ShadowTexImage3D(GLenum target, GLint level, GLint internalFormat, GLsizei width, GLsizei height,
                                   GLsizei depth, GLint border, GLenum format, GLenum type, const void* pixels)
    {
        g_driver.texImage3D(target, level, internalFormat, width, height, depth, border, format, type, pixels);
        StepStorageEpoch();
    }

    void APIENTRY ShadowTexImage2DMultisample(GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width,
                                              GLsizei height, GLboolean fixedSampleLocations)
    {
        g_driver.texImage2DMultisample(target, samples, internalFormat, width, height, fixedSampleLocations);
        StepStorageEpoch();
    }

    void APIENTRY ShadowTexStorage2D(GLenum target, GLsizei levels, GLenum internalFormat, GLsizei width,
                                     GLsizei height)
    {
        g_driver.texStorage2D(target, levels, internalFormat, width, height);
        StepStorageEpoch();
    }

    void APIENTRY ShadowTexStorage3D(GLenum target, GLsizei levels, GLenum internalFormat, GLsizei width,
                                     GLsizei height, GLsizei depth)
    {
        g_driver.texStorage3D(target, levels, internalFormat, width, height, depth);
        StepStorageEpoch();
    }

    void APIENTRY ShadowTexStorage2DMultisample(GLenum target, GLsizei samples, GLenum internalFormat, GLsizei width,
                                                GLsizei height, GLboolean fixedSampleLocations)
    {
        g_driver.texStorage2DMultisample(target, samples, internalFormat, width, height, fixedSampleLocations);
        StepStorageEpoch();
    }

    void APIENTRY ShadowRenderbufferStorage(GLenum target, GLenum internalFormat, GLsizei width, GLsizei height)
    {
        g_driver.renderbufferStorage(target, internalFormat, width, height);
        StepStorageEpoch();
    }

    void APIENTRY ShadowRenderbufferStorageMultisample(GLenum target, GLsizei samples, GLenum internalFormat,
                                                       GLsizei width, GLsizei height)
    {
        g_driver.renderbufferStorageMultisample(target, samples, internalFormat, width, height);
        StepStorageEpoch();
    }

    // --- Questions passed through, counted ---------------------------------

    template <int Index, typename Function>
    struct Passed
    {
        static inline Function driver = nullptr;
    };

    template <int Index, typename Result, typename... Arguments>
    Result APIENTRY CountedQuestion(Arguments... arguments)
    {
        CountAsked();
        return Passed<Index, Result(APIENTRY*)(Arguments...)>::driver(arguments...);
    }

    template <int Index, typename Result, typename... Arguments>
    void PassCounted(Result(APIENTRY*& slot)(Arguments...))
    {
        if (slot == nullptr)
        {
            return;
        }
        Passed<Index, Result(APIENTRY*)(Arguments...)>::driver = slot;
        slot = &CountedQuestion<Index, Result, Arguments...>;
    }

    // Takes a slot of glad's table: the driver's function kept, the shadow's
    // put in its place. A slot glad left empty (an entry point this driver
    // lacks) stays empty.
    template <typename Function>
    void Take(Function& slot, Function& driver, Function shadow)
    {
        if (slot == nullptr)
        {
            return;
        }
        driver = slot;
        slot = shadow;
    }
}

void GLStateShadow::Install()
{
    if (g_isInstalled)
    {
        return;
    }
    const char* setting = std::getenv("GHOST_GL_SHADOW");
    if (setting != nullptr && std::strcmp(setting, "off") == 0)
    {
        g_mode = Mode::Off;
    }
    else if (setting != nullptr && std::strcmp(setting, "check") == 0)
    {
        g_mode = Mode::Check;
    }
    g_isInstalled = true;
    t_isShadowed = true;

    Take(glad_glGetIntegerv, g_driver.getIntegerv, &ShadowGetIntegerv);
    Take(glad_glGetFloatv, g_driver.getFloatv, &ShadowGetFloatv);
    Take(glad_glGetBooleanv, g_driver.getBooleanv, &ShadowGetBooleanv);
    Take(glad_glIsEnabled, g_driver.isEnabled, &ShadowIsEnabled);
    Take(glad_glGetUniformLocation, g_driver.getUniformLocation, &ShadowGetUniformLocation);
    Take(glad_glCheckFramebufferStatus, g_driver.checkFramebufferStatus, &ShadowCheckFramebufferStatus);
    Take(glad_glGetFramebufferAttachmentParameteriv, g_driver.getFramebufferAttachmentParameteriv,
         &ShadowGetFramebufferAttachmentParameteriv);
    Take(glad_glGetRenderbufferParameteriv, g_driver.getRenderbufferParameteriv, &ShadowGetRenderbufferParameteriv);

    Take(glad_glEnable, g_driver.enable, &ShadowEnable);
    Take(glad_glDisable, g_driver.disable, &ShadowDisable);
    Take(glad_glEnablei, g_driver.enablei, &ShadowEnablei);
    Take(glad_glDisablei, g_driver.disablei, &ShadowDisablei);
    Take(glad_glBindFramebuffer, g_driver.bindFramebuffer, &ShadowBindFramebuffer);
    Take(glad_glDeleteFramebuffers, g_driver.deleteFramebuffers, &ShadowDeleteFramebuffers);
    Take(glad_glUseProgram, g_driver.useProgram, &ShadowUseProgram);
    Take(glad_glBindVertexArray, g_driver.bindVertexArray, &ShadowBindVertexArray);
    Take(glad_glDeleteVertexArrays, g_driver.deleteVertexArrays, &ShadowDeleteVertexArrays);
    Take(glad_glBindRenderbuffer, g_driver.bindRenderbuffer, &ShadowBindRenderbuffer);
    Take(glad_glDeleteRenderbuffers, g_driver.deleteRenderbuffers, &ShadowDeleteRenderbuffers);
    Take(glad_glActiveTexture, g_driver.activeTexture, &ShadowActiveTexture);
    Take(glad_glBindTexture, g_driver.bindTexture, &ShadowBindTexture);
    Take(glad_glDeleteTextures, g_driver.deleteTextures, &ShadowDeleteTextures);
    Take(glad_glBindTextures, g_driver.bindTextures, &ShadowBindTextures);
    Take(glad_glBindTextureUnit, g_driver.bindTextureUnit, &ShadowBindTextureUnit);
    Take(glad_glBindBuffer, g_driver.bindBuffer, &ShadowBindBuffer);
    Take(glad_glDeleteBuffers, g_driver.deleteBuffers, &ShadowDeleteBuffers);
    Take(glad_glViewport, g_driver.viewport, &ShadowViewport);
    Take(glad_glScissor, g_driver.scissor, &ShadowScissor);
    Take(glad_glClearColor, g_driver.clearColor, &ShadowClearColor);
    Take(glad_glClear, g_driver.clear, &ShadowClear);
    Take(glad_glClearBufferfv, g_driver.clearBufferfv, &ShadowClearBufferfv);
    Take(glad_glDepthMask, g_driver.depthMask, &ShadowDepthMask);
    Take(glad_glColorMask, g_driver.colorMask, &ShadowColorMask);
    Take(glad_glDepthFunc, g_driver.depthFunc, &ShadowDepthFunc);
    Take(glad_glBlendFunc, g_driver.blendFunc, &ShadowBlendFunc);
    Take(glad_glBlendFuncSeparate, g_driver.blendFuncSeparate, &ShadowBlendFuncSeparate);
    Take(glad_glBlendEquation, g_driver.blendEquation, &ShadowBlendEquation);
    Take(glad_glBlendEquationSeparate, g_driver.blendEquationSeparate, &ShadowBlendEquationSeparate);
    Take(glad_glPixelStorei, g_driver.pixelStorei, &ShadowPixelStorei);
    Take(glad_glLinkProgram, g_driver.linkProgram, &ShadowLinkProgram);
    Take(glad_glDeleteProgram, g_driver.deleteProgram, &ShadowDeleteProgram);
    Take(glad_glProgramBinary, g_driver.programBinary, &ShadowProgramBinary);
    Take(glad_glFramebufferTexture2D, g_driver.framebufferTexture2D, &ShadowFramebufferTexture2D);
    Take(glad_glFramebufferTexture, g_driver.framebufferTexture, &ShadowFramebufferTexture);
    Take(glad_glFramebufferTextureLayer, g_driver.framebufferTextureLayer, &ShadowFramebufferTextureLayer);
    Take(glad_glFramebufferRenderbuffer, g_driver.framebufferRenderbuffer, &ShadowFramebufferRenderbuffer);
    Take(glad_glDrawBuffer, g_driver.drawBuffer, &ShadowDrawBuffer);
    Take(glad_glDrawBuffers, g_driver.drawBuffers, &ShadowDrawBuffers);
    Take(glad_glReadBuffer, g_driver.readBuffer, &ShadowReadBuffer);
    Take(glad_glTexImage2D, g_driver.texImage2D, &ShadowTexImage2D);
    Take(glad_glTexImage3D, g_driver.texImage3D, &ShadowTexImage3D);
    Take(glad_glTexImage2DMultisample, g_driver.texImage2DMultisample, &ShadowTexImage2DMultisample);
    Take(glad_glTexStorage2D, g_driver.texStorage2D, &ShadowTexStorage2D);
    Take(glad_glTexStorage3D, g_driver.texStorage3D, &ShadowTexStorage3D);
    Take(glad_glTexStorage2DMultisample, g_driver.texStorage2DMultisample, &ShadowTexStorage2DMultisample);
    Take(glad_glRenderbufferStorage, g_driver.renderbufferStorage, &ShadowRenderbufferStorage);
    Take(glad_glRenderbufferStorageMultisample, g_driver.renderbufferStorageMultisample,
         &ShadowRenderbufferStorageMultisample);

    Take(glad_glUniform1f, g_driver.uniform1f, &ShadowUniform1f);
    Take(glad_glUniform2f, g_driver.uniform2f, &ShadowUniform2f);
    Take(glad_glUniform3f, g_driver.uniform3f, &ShadowUniform3f);
    Take(glad_glUniform4f, g_driver.uniform4f, &ShadowUniform4f);
    Take(glad_glUniform1i, g_driver.uniform1i, &ShadowUniform1i);
    Take(glad_glUniform2i, g_driver.uniform2i, &ShadowUniform2i);
    Take(glad_glUniform3i, g_driver.uniform3i, &ShadowUniform3i);
    Take(glad_glUniform4i, g_driver.uniform4i, &ShadowUniform4i);
    Take(glad_glUniform1ui, g_driver.uniform1ui, &ShadowUniform1ui);
    Take(glad_glUniform1fv, g_driver.uniform1fv, &ShadowUniform1fv);
    Take(glad_glUniform2fv, g_driver.uniform2fv, &ShadowUniform2fv);
    Take(glad_glUniform3fv, g_driver.uniform3fv, &ShadowUniform3fv);
    Take(glad_glUniform4fv, g_driver.uniform4fv, &ShadowUniform4fv);
    Take(glad_glUniform1iv, g_driver.uniform1iv, &ShadowUniform1iv);
    Take(glad_glUniform4uiv, g_driver.uniform4uiv, &ShadowUniform4uiv);
    Take(glad_glUniformMatrix2fv, g_driver.uniformMatrix2fv, &ShadowUniformMatrix2fv);
    Take(glad_glUniformMatrix3fv, g_driver.uniformMatrix3fv, &ShadowUniformMatrix3fv);
    Take(glad_glUniformMatrix4fv, g_driver.uniformMatrix4fv, &ShadowUniformMatrix4fv);

    // The rest that ask, passed through and counted.
    PassCounted<0>(glad_glGetError);
    PassCounted<1>(glad_glGetQueryObjectiv);
    PassCounted<2>(glad_glGetQueryObjectuiv);
    PassCounted<3>(glad_glGetQueryObjecti64v);
    PassCounted<4>(glad_glGetQueryObjectui64v);
    PassCounted<5>(glad_glGetIntegeri_v);
    PassCounted<6>(glad_glGetTexLevelParameteriv);
    PassCounted<7>(glad_glGetProgramiv);
    PassCounted<8>(glad_glGetShaderiv);
    PassCounted<9>(glad_glGetQueryiv);
    PassCounted<10>(glad_glGetInteger64v);
    PassCounted<11>(glad_glGetString);
    PassCounted<12>(glad_glGetStringi);

    const char* modeName = (g_mode == Mode::Off) ? "off" : (g_mode == Mode::Check ? "check" : "on");
    LogService::Log(std::string("[GLStateShadow] The GL's state is kept on the main thread (GHOST_GL_SHADOW ") +
                    modeName + ").");
}

void GLStateShadow::Forget()
{
    g_state = State();
    g_attachments.clear();
}

bool GLStateShadow::WatchUniforms(unsigned int program)
{
    if (!IsShadowed() || program == 0)
    {
        return false;
    }
    g_state.watchedUniforms[program];
    NoteWatchedInUse();
    return true;
}

const GLStateShadow::UniformValue* GLStateShadow::WatchedUniform(unsigned int program, int location)
{
    if (!IsShadowed())
    {
        return nullptr;
    }
    auto watched = g_state.watchedUniforms.find(program);
    if (watched == g_state.watchedUniforms.end())
    {
        return nullptr;
    }
    auto found = watched->second.find(location);
    if (found == watched->second.end())
    {
        return nullptr;
    }
    const UniformValue& kept = found->second;
    if (g_mode == Mode::Check)
    {
        // The first element, which the driver answers for the location.
        std::array<std::uint32_t, 16> driver{};
        if (kept.type == UniformValue::Type::Integer)
        {
            glGetUniformiv(program, location, reinterpret_cast<GLint*>(driver.data()));
        }
        else if (kept.type == UniformValue::Type::UnsignedInteger)
        {
            glGetUniformuiv(program, location, reinterpret_cast<GLuint*>(driver.data()));
        }
        else
        {
            glGetUniformfv(program, location, reinterpret_cast<GLfloat*>(driver.data()));
        }
        if (std::memcmp(driver.data(), kept.words.data(), static_cast<size_t>(kept.components) * sizeof(std::uint32_t)) != 0)
        {
            LogDifference("the uniform at " + std::to_string(location) + " of program " + std::to_string(program));
        }
    }
    return &kept;
}
