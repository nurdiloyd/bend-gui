#include "BendGUI.h"
#include <iostream>
#include <filesystem>
#include <fstream>
#include <vector>
#include <map>
#include <limits>
#include <algorithm>
#include <cmath>
#include <glm/gtc/matrix_transform.hpp>
#include <glm/gtc/type_ptr.hpp>

#define STB_TRUETYPE_IMPLEMENTATION
#include <stb_truetype.h>
#define STB_IMAGE_IMPLEMENTATION
// stbi_load's path is UTF-8 on Windows too, rather than the ANSI code page.
#define STBI_WINDOWS_UTF8
#include <stb/stb_image.h>
#include <GLFW/glfw3.h>

namespace BendGUI {

    namespace {
        GLuint guiVAO, guiVBO;
        GLuint guiShader;
        
        GLuint fontVAO, fontVBO;
        GLuint textShader;

        // DrawCurve's strip, streamed each call as the text's quads are.
        GLuint curveVAO, curveVBO;
        GLuint curveShader;
        GLint loc_proj_curve, loc_color_curve, loc_halfWidth_curve, loc_length_curve, loc_dashLength_curve,
            loc_gapLength_curve, loc_dashPhase_curve;
        // Basic Latin, Latin-1 and Latin Extended-A, U+0020 to U+017F, in one
        // run because stbtt_BakeFontBitmap bakes one (BendGUI.h, LoadFont).
        constexpr unsigned int kFirstGlyph = 0x20;
        constexpr unsigned int kGlyphEnd = 0x180;

        // A font baked into an atlas of its own. The first is the default
        // (LoadFont); AddFont adds the others, and UseFont chooses which one
        // text is drawn and measured in until the frame ends.
        // The same font baked smaller, which text drawn small is drawn
        // from: a glyph taken from the full bake at a third of its size or
        // less is sampled too sparsely for its thin strokes, which drop out
        // (Courier Prime at 10 px on a 1x display).
        struct FontLevel
        {
            GLuint texture = 0;
            int atlasSide = 0;
            float size = 0.0f;
            stbtt_bakedchar glyphs[kGlyphEnd - kFirstGlyph];
        };
        // Halved while it stays at least this many pixels.
        constexpr float kSmallestLevelPixels = 12.0f;
        constexpr int kMostFontLevels = 2;
        constexpr int kFullAtlasSide = 2048;

        struct FontFace
        {
            GLuint texture = 0;
            stbtt_bakedchar glyphs[kGlyphEnd - kFirstGlyph];
            // What it was baked from, so the same font asked for again is
            // the one already baked.
            std::string path;
            float size = 0.0f;
            // Every text is measured by the full bake, so where it lies does
            // not depend on which one draws it.
            std::vector<FontLevel> smaller;
        };
        std::vector<FontFace> s_fonts(1);
        int s_currentFont = 0;

        FontFace& CurrentFont()
        {
            return s_fonts[static_cast<size_t>(s_currentFont)];
        }

        // `fontPath` baked at `fontSize` into `face`, its atlas made anew,
        // and at the smaller sizes it is drawn from.
        bool BakeFont(const std::string& fontPath, float fontSize, FontFace& face);
        // One atlas `side` pixels square of `font` at `fontSize`, made anew
        // in `texture`.
        void BakeAtlas(const unsigned char* font, float fontSize, int side, stbtt_bakedchar* glyphs, GLuint& texture,
                       const std::string& fontPath);

        // The baked glyph for a codepoint, or null for one the atlas lacks and
        // for the C0 and C1 controls, which draw nothing.
        const stbtt_bakedchar* FindGlyph(unsigned int codepoint)
        {
            if (codepoint < kFirstGlyph || codepoint >= kGlyphEnd)
            {
                return nullptr;
            }
            if (codepoint >= 0x7F && codepoint < 0xA0)
            {
                return nullptr;
            }
            return &CurrentFont().glyphs[codepoint - kFirstGlyph];
        }

        float GlyphAdvance(unsigned int codepoint)
        {
            const stbtt_bakedchar* glyph = FindGlyph(codepoint);
            if (glyph == nullptr)
            {
                return 0.0f;
            }
            return glyph->xadvance;
        }

        // A UTF-8 continuation byte, 10xxxxxx: never where a character starts.
        bool IsContinuationByte(char byte)
        {
            return (static_cast<unsigned char>(byte) & 0xC0) == 0x80;
        }

        // How many characters (UTF-8 code points) the text holds.
        int CharacterCount(const std::string& text)
        {
            int count = 0;
            for (char byte : text)
            {
                if (!IsContinuationByte(byte))
                {
                    count++;
                }
            }
            return count;
        }

        // The byte where the character before `index` starts, so a cursor
        // stepping left never lands inside a multibyte character.
        int PreviousCharacterStart(const std::string& text, int index)
        {
            if (index <= 0)
            {
                return 0;
            }
            int start = index - 1;
            while (start > 0 && IsContinuationByte(text[start]))
            {
                start--;
            }
            return start;
        }

        // The byte just past the character at `index`.
        int NextCharacterEnd(const std::string& text, int index)
        {
            if (index >= static_cast<int>(text.length()))
            {
                return static_cast<int>(text.length());
            }
            unsigned int codepoint = 0;
            return index + static_cast<int>(DecodeUtf8(text, index, codepoint));
        }

        void AppendUtf8(std::string& text, unsigned int codepoint)
        {
            if (codepoint < 0x80)
            {
                text += static_cast<char>(codepoint);
            }
            else if (codepoint < 0x800)
            {
                text += static_cast<char>(0xC0 | (codepoint >> 6));
                text += static_cast<char>(0x80 | (codepoint & 0x3F));
            }
            else if (codepoint < 0x10000)
            {
                text += static_cast<char>(0xE0 | (codepoint >> 12));
                text += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (codepoint & 0x3F));
            }
            else
            {
                text += static_cast<char>(0xF0 | (codepoint >> 18));
                text += static_cast<char>(0x80 | ((codepoint >> 12) & 0x3F));
                text += static_cast<char>(0x80 | ((codepoint >> 6) & 0x3F));
                text += static_cast<char>(0x80 | (codepoint & 0x3F));
            }
        }
        
        static GLint loc_proj_gui = -1;
        static GLint loc_model_gui = -1;
        static GLint loc_color_gui = -1;
        static GLint loc_dim_gui = -1;
        static GLint loc_rad_gui = -1;
        static GLint loc_smoothing_gui = -1;
        static GLint loc_borderWidth_gui = -1;
        static GLint loc_borderColor_gui = -1;
        static GLint loc_invert_gui = -1;
        static GLint loc_glowWidth_gui = -1;
        static GLint loc_shadowBlur_gui = -1;
        static GLint loc_colorField_gui = -1;
        static GLint loc_gradientColor_gui = -1;
        static GLint loc_gradientActive_gui = -1;
        
        static GLint loc_proj_txt = -1;
        static GLint loc_color_txt = -1;
        
        GLuint iconShader;
        static GLint loc_proj_icon = -1;
        static GLint loc_model_icon = -1;
        static GLint loc_tint_icon = -1;
        static GLint loc_in_colour_icon = -1;

        // The rounded clip's uniforms, which every program has: each draw sets
        // them from s_roundedClip, so a widget never has to know it is clipped.
        struct ClipUniforms
        {
            GLint pixelScale = -1;
            GLint rect = -1;
            GLint radius = -1;
            GLint smoothing = -1;
            GLint active = -1;
        };
        static ClipUniforms s_guiClipUniforms;
        static ClipUniforms s_textClipUniforms;
        static ClipUniforms s_iconClipUniforms;
        static ClipUniforms s_curveClipUniforms;

        struct RoundedClip
        {
            float x = 0.0f;
            float y = 0.0f;
            float w = 0.0f;
            float h = 0.0f;
            float radius = 0.0f;
            // As the shaders read a corner's profile: ShaderSmoothing below.
            float smoothing = -1.0f;
            bool active = false;
        };
        static RoundedClip s_roundedClip;

        // The profile a Corner made from a radius alone takes (SetDefaultCorner).
        static Corner::Profile s_defaultCornerProfile = Corner::Profile::Superellipse;
        static float s_defaultCornerSmoothing = DefaultCornerSmoothing;

        // A corner's profile and smoothing as one number for the shaders, which
        // read a smoothing below zero as the Superellipse profile and any other
        // as the Smooth profile at that smoothing (RoundedRectDistance below).
        float ShaderSmoothing(const Corner& corner)
        {
            if (corner.profile == Corner::Profile::Superellipse)
            {
                return -1.0f;
            }
            return std::min(std::max(corner.smoothing, 0.0f), 1.0f);
        }
        
        int s_width = 0;
        int s_height = 0;

        // BeginRotation's turn, about its centre, or none: applied after the
        // window's projection to everything drawn, so a shape's own corners,
        // a rounded clip's and a picture's stay in its unturned coordinates.
        static glm::mat4 s_rotation = glm::mat4(1.0f);

        // The window's projection, and the turn of what is drawn now.
        static glm::mat4 Projection()
        {
            return glm::ortho(0.0f, (float)s_width, (float)s_height, 0.0f) * s_rotation;
        }

        int s_fbWidth = 0;
        int s_fbHeight = 0;
        double s_mouseX = 0;
        double s_mouseY = 0;
        double s_mouseDownX = 0;
        double s_mouseDownY = 0;
        bool s_leftDown = false;
        bool s_wasLeftDown = false;

        bool s_enterPressed = false;
        std::string* s_activeInput = nullptr;
        // The one input that takes no more than so many characters
        // (LimitInputCharacters); null when none does.
        const std::string* s_limitedInput = nullptr;
        int s_limitedInputCharacters = 0;

        // How many more characters the active input takes: as many as it likes
        // unless it is the limited one.
        int ActiveInputRoom()
        {
            if (s_activeInput == nullptr || s_activeInput != s_limitedInput)
            {
                return std::numeric_limits<int>::max();
            }
            return std::max(0, s_limitedInputCharacters - CharacterCount(*s_activeInput));
        }

        // INPUT SOURCES (BendGUI.h). The globals above and s_scrollDeltaY are
        // the pointer of the source being drawn in; the other one waits here.
        struct InputSourceState
        {
            double mouseX = 0;
            double mouseY = 0;
            double mouseDownX = 0;
            double mouseDownY = 0;
            bool leftDown = false;
            bool wasLeftDown = false;
            double scrollDeltaY = 0;
        };
        InputSourceState s_inputSources[2];
        int s_currentInputSource = BaseInputSource;
        // The source the focused field was focused from: its keys are those.
        int s_activeInputSource = BaseInputSource;

        bool IsFromSource(int eventSource, int source)
        {
            return eventSource < 0 || eventSource == source;
        }
        double s_scrollDeltaY = 0;
        int s_cursorPos = -1;
        int s_selectionStart = -1;
        bool s_isSelecting = false;
        glm::vec4 s_textSelectionColor = glm::vec4(0.2f, 0.5f, 1.0f, 0.5f);

        std::string s_activeSelectableId = "";
        int s_selStartLine = -1;
        int s_selStartChar = -1;
        int s_selEndLine = -1;
        int s_selEndChar = -1;
        int s_selStartAbsIdx = -1;
        int s_selEndAbsIdx = -1;
        bool s_selectableIsSelecting = false;
        std::vector<std::string> s_activeSelectableLines;

        int CalculateCursorPos(const std::string& text, float relX, float scale) {
            if (relX <= 0) return 0;
            float w = 0;
            float baseScale = scale * 0.5f;
            // The answer is a byte index, always where a character starts.
            size_t index = 0;
            while (index < text.length())
            {
                unsigned int codepoint = 0;
                size_t length = DecodeUtf8(text, index, codepoint);
                float charW = GlyphAdvance(codepoint) * baseScale;
                if (relX < w + charW / 2.0f)
                {
                    return static_cast<int>(index);
                }
                w += charW;
                index += length;
            }
            return text.length();
        }
        struct ScrollRect { float x, y, w, h; bool active; };
        ScrollRect s_scrollRect = {0,0,0,0, false};

        // LAYERS (BendGUI.h). Each layer's place last frame, by id (1 for the
        // first opened; the base layer is 0), and what each covered then —
        // which this frame's widgets ask — beside the same two being collected
        // this frame for the next.
        struct CoveredRect
        {
            float x;
            float y;
            float w;
            float h;
            int layerPlace;
        };
        std::map<std::string, int> s_layerPlaces;
        std::map<std::string, int> s_nextLayerPlaces;
        std::vector<CoveredRect> s_coveredRects;
        std::vector<CoveredRect> s_nextCoveredRects;
        // The layers open now, innermost last, and how many were opened this frame.
        std::vector<std::string> s_openLayers;
        int s_layersOpened = 0;

        // The frame being drawn's counts, and the last whole frame's.
        FrameStats s_frameStats;
        FrameStats s_lastFrameStats;

        // Where buttons and fields were drawn (IsOverWidget): the last frame
        // that ended, and the one being drawn. A hit test between frames reads
        // the first, which is whole.
        struct WidgetRect
        {
            float x;
            float y;
            float w;
            float h;
        };
        std::vector<WidgetRect> s_widgetRects;
        std::vector<WidgetRect> s_nextWidgetRects;

        // Where the layer being drawn in stood last frame: 0 for the base
        // layer, above everything for one not seen then.
        int CurrentLayerPlace()
        {
            if (s_openLayers.empty())
            {
                return 0;
            }
            auto found = s_layerPlaces.find(s_openLayers.back());
            return (found != s_layerPlaces.end()) ? found->second : std::numeric_limits<int>::max();
        }

        // Whether the pointer at this point is the current layer's to see:
        // false when a layer above it covered the point last frame.
        bool IsPointForCurrentLayer(double pointX, double pointY)
        {
            int place = CurrentLayerPlace();
            for (const CoveredRect& covered : s_coveredRects)
            {
                if (covered.layerPlace > place && pointX >= covered.x && pointX <= covered.x + covered.w &&
                    pointY >= covered.y && pointY <= covered.y + covered.h)
                {
                    return false;
                }
            }
            return true;
        }

        static GLFWwindow* s_window = nullptr;
        static GLFWcursor* s_handCursor = nullptr;
        static GLFWcursor* s_arrowCursor = nullptr;
        static GLFWcursor* s_ibeamCursor = nullptr;
        static bool s_anyButtonHovered = false;
        static bool s_anyInputHovered = false;
        // The shape the last frame asked for, and the one shown where a frame
        // asks for none of its own (SetCursorShapeElsewhere).
        static CursorShape s_cursorShape = CursorShape::Arrow;
        static CursorShape s_cursorShapeElsewhere = CursorShape::Arrow;

        // The modifier keys, latched from the key events ProcessKey is handed
        // rather than polled from GLFW: a key an agent injects through the
        // agent server reaches ProcessKey and never GLFW's own key table, and
        // a player may have no window to poll. GLFW's codes 340-347, left and
        // right of Shift, Control, Alt and Super.
        const int kFirstModifierKey = 340;
        const int kModifierKeyCount = 8;
        static bool s_modifierDown[kModifierKeyCount] = {};

        bool IsModifierDown(int leftKey, int rightKey)
        {
            return s_modifierDown[leftKey - kFirstModifierKey] || s_modifierDown[rightKey - kFirstModifierKey];
        }

        bool IsShiftDown()
        {
            return IsModifierDown(GLFW_KEY_LEFT_SHIFT, GLFW_KEY_RIGHT_SHIFT);
        }

        bool IsAltDown()
        {
            return IsModifierDown(GLFW_KEY_LEFT_ALT, GLFW_KEY_RIGHT_ALT);
        }

        // The key text shortcuts are chorded with: Command on macOS, Control
        // everywhere else (windows-port.md D7).
        bool IsCommandKeyDown()
        {
#ifdef __APPLE__
            return IsModifierDown(GLFW_KEY_LEFT_SUPER, GLFW_KEY_RIGHT_SUPER);
#else
            return IsModifierDown(GLFW_KEY_LEFT_CONTROL, GLFW_KEY_RIGHT_CONTROL);
#endif
        }

        // Read before every fragment shader below, which is why they carry no
        // #version of their own: the signed distance to a rounded rect in
        // either corner profile (Corner in BendGUI.h), which the panel is drawn
        // by and the rounded clip measured with. WorldPos is the fragment in
        // window points, top-left origin, which each vertex shader hands down.
        const char* fragmentHeaderCode = R"(
        #version 330 core
        uniform float pixelScale;
        uniform vec4 clipRect;
        uniform float clipRadius;
        uniform float clipSmoothing;
        uniform float clipActive;

        // The Superellipse corner: the signed distance from `p`, measured from
        // the rect's centre, to a rect of half size `b` whose corners are L4
        // superellipses of radius `r`, negative inside. Exact along the edges;
        // first order about the corner's curve, as the L4 norm less the radius
        // over the norm's gradient, which is within a small fraction of a pixel
        // for any radius above a few.
        float boxSDF(vec2 p, vec2 b, float r) {
            vec2 d = abs(p) - b + vec2(r);
            vec2 md = max(d, 0.0);
            float minD = min(max(d.x, d.y), 0.0);

            if (md.x == 0.0 && md.y == 0.0) return minD - r;

            float x2 = md.x * md.x;
            float y2 = md.y * md.y;
            float x4 = x2 * x2;
            float y4 = y2 * y2;

            float pNorm = pow(x4 + y4, 0.25);

            float gradLen = 1.0;
            if (pNorm > 0.0) {
                float x3 = md.x * x2;
                float y3 = md.y * y2;
                gradLen = sqrt(x3*x3 + y3*y3) / pow(x4 + y4, 0.75);
            }

            return minD + ((pNorm - r) / gradLen);
        }

        // The Smooth corner, in the frame of whichever corner a fragment is
        // nearest: the vertex at the origin, the two edges along the axes, and
        // the rect's inside where both coordinates are positive (`inside` is
        // how far the fragment is in from each of those edges).
        //
        // The ramp that eases the arc into an edge is defined by its
        // curvature. Over its arc length rampLength = 2 r turn (turn being
        // the heading it gains, 45 degrees times the smoothing) the curvature
        // rises from 0 to 1/r as the smoothstep 3v^2 - 2v^3 of v = sigma /
        // rampLength, so it leaves the edge and joins the arc with the
        // curvature's rate of change at zero as well. Its heading is that
        // curvature's integral, turn (2v^3 - v^4), and its position the
        // integral of the heading's cosine and sine, taken by five-point
        // Gauss-Legendre quadrature: the heading is a smooth polynomial that
        // turns at most 45 degrees, so five points are exact to past single
        // precision. The arc's centre is where the ramp's own osculating
        // circle lands at its end, (arcCentre, arcCentre) on the diagonal: a
        // ramp whose curvature only rises can never land it on the circle
        // tangent to both edges, which is why it sits a little past r. The
        // ramps leave the edges rampStart along them, and a fragment measures
        // its distance to whichever piece faces it: an edge past rampStart,
        // the arc within 45 - turn degrees of the diagonal about the centre,
        // or the ramp on its side of the diagonal, found by Newton's method on
        // the ramp's arc length from a guess that takes the ramp for the edge
        // it leaves; two steps put the nearest point within 1e-6 r for any
        // fragment nearer than 0.7 r, which is as deep as the inner glow's
        // contours reach.
        const float GaussNode[5] = float[5](0.04691008, 0.23076534, 0.5, 0.76923466, 0.95308992);
        const float GaussWeight[5] = float[5](0.11846344, 0.23931434, 0.28444444, 0.23931434, 0.11846344);

        float RampHeading(float turn, float v)
        {
            float v3 = v * v * v;
            return turn * (2.0 * v3 - v3 * v);
        }

        // How far along the edge, and in from it, the ramp has travelled after
        // arc length `sigma`.
        vec2 RampTravel(float turn, float rampLength, float sigma)
        {
            vec2 sum = vec2(0.0);
            for (int node = 0; node < 5; node++)
            {
                float heading = RampHeading(turn, sigma * GaussNode[node] / rampLength);
                sum += GaussWeight[node] * vec2(cos(heading), sin(heading));
            }
            return sum * sigma;
        }

        // The ramp that leaves the bottom edge at (rampStart, 0) towards the
        // corner, at arc length `sigma`: its point, its tangent, its inward
        // normal and its curvature.
        void RampPoint(float r, float turn, float rampLength, float rampStart, float sigma,
                       out vec2 point, out vec2 tangent, out vec2 normal, out float curvature)
        {
            vec2 travel = RampTravel(turn, rampLength, sigma);
            float v = sigma / rampLength;
            float heading = RampHeading(turn, v);
            point = vec2(rampStart - travel.x, travel.y);
            tangent = vec2(-cos(heading), sin(heading));
            normal = vec2(sin(heading), cos(heading));
            curvature = (3.0 * v * v - 2.0 * v * v * v) / r;
        }

        // Signed distance from `inside` to that ramp, positive outside the shape.
        float SmoothRampDistance(vec2 inside, float r, float turn, float rampLength, float rampStart)
        {
            float sigma = clamp(rampStart - inside.x, 0.0, rampLength);
            vec2 point;
            vec2 tangent;
            vec2 normal;
            float curvature;
            RampPoint(r, turn, rampLength, rampStart, sigma, point, tangent, normal, curvature);
            for (int step = 0; step < 2; step++)
            {
                vec2 toPoint = point - inside;
                // Flat where the fragment nears the ramp's centre of curvature,
                // deep inside, where the estimate is already as good as needed.
                float slope = 1.0 + curvature * dot(toPoint, normal);
                if (slope < 0.05)
                {
                    break;
                }
                sigma = clamp(sigma - dot(toPoint, tangent) / slope, 0.0, rampLength);
                RampPoint(r, turn, rampLength, rampStart, sigma, point, tangent, normal, curvature);
            }
            return -dot(inside - point, normal);
        }

        // The Smooth corner: the signed distance from `p`, measured from the
        // rect's centre, to a rect of half size `b` with Smooth corners of
        // radius `radius` at `smoothing`, negative inside.
        float SmoothRoundedRectDistance(vec2 p, vec2 b, float radius, float smoothing)
        {
            vec2 inside = b - abs(p);
            float halfMin = min(b.x, b.y);
            float r = min(radius, halfMin);
            // The ramps start at most r (1 + 0.84 s) along an edge: a smoothing
            // that would carry them past the edge's middle is cut to one that
            // keeps them this side of it, as a radius past half the side was.
            float s = clamp(min(smoothing, (halfMin / max(r, 1e-6) - 1.0) / 0.84), 0.0, 1.0);
            float turn = 0.78539816 * s;
            float rampLength = 2.0 * r * turn;
            if (rampLength < 1e-4)
            {
                // A plain round corner, or a square one: the usual rounded box.
                vec2 outward = vec2(r) - inside;
                return length(max(outward, 0.0)) + min(max(outward.x, outward.y), 0.0) - r;
            }
            vec2 travel = RampTravel(turn, rampLength, rampLength);
            float arcCentre = travel.y + r * cos(turn);
            float rampStart = arcCentre - r * sin(turn) + travel.x;
            if (inside.x >= rampStart && inside.y >= rampStart)
            {
                return -min(inside.x, inside.y);
            }
            if (inside.x >= rampStart)
            {
                return -inside.y;
            }
            if (inside.y >= rampStart)
            {
                return -inside.x;
            }
            vec2 fromCentre = inside - vec2(arcCentre);
            float across = fromCentre.x - fromCentre.y;
            float along = fromCentre.x + fromCentre.y;
            if (along < 0.0 && abs(across) <= -along * tan(0.78539816 - turn))
            {
                return length(fromCentre) - r;
            }
            if (across > 0.0)
            {
                return SmoothRampDistance(inside, r, turn, rampLength, rampStart);
            }
            return SmoothRampDistance(inside.yx, r, turn, rampLength, rampStart);
        }

        // The distance every shape is drawn and clipped by: a `smoothing`
        // below zero is the Superellipse profile, any other the Smooth one at
        // that smoothing (ShaderSmoothing on the C++ side).
        float RoundedRectDistance(vec2 p, vec2 b, float radius, float smoothing)
        {
            if (smoothing < 0.0)
            {
                return boxSDF(p, b, radius);
            }
            return SmoothRoundedRectDistance(p, b, radius, smoothing);
        }

        // How much of the fragment at `point` the rounded clip keeps: all of it
        // with no clip, and inside one the same anti-aliased edge as a panel's.
        float ClipCoverage(vec2 point)
        {
            if (clipActive < 0.5)
            {
                return 1.0;
            }

            vec2 halfSize = clipRect.zw * 0.5;
            float distance = RoundedRectDistance(point - (clipRect.xy + halfSize), halfSize, clipRadius, clipSmoothing);
            float fw = 1.0 / max(pixelScale, 1.0);
            return clamp(0.5 - distance / fw, 0.0, 1.0);
        }
        )";

        const char* textVShaderCode = R"(
        #version 330 core
        layout (location = 0) in vec4 vertex; // <vec2 pos, vec2 tex>
        uniform mat4 projection;
        out vec2 TexCoords;
        out vec2 WorldPos;
        void main() {
            gl_Position = projection * vec4(vertex.xy, 0.0, 1.0);
            TexCoords = vertex.zw;
            WorldPos = vertex.xy;
        }
        )";

        const char* textFShaderCode = R"(
        in vec2 TexCoords;
        in vec2 WorldPos;
        out vec4 FragColor;
        uniform sampler2D text;
        uniform vec4 textColor;
        void main() {
            vec4 sampled = vec4(1.0, 1.0, 1.0, texture(text, TexCoords).r);
            FragColor = textColor * sampled;
            FragColor.a *= ClipCoverage(WorldPos);
        }
        )";

        const char* iconVShaderCode = R"(
        #version 330 core
        layout (location = 0) in vec2 aPos;
        uniform mat4 projection;
        uniform mat4 model;
        out vec2 TexCoord;
        out vec2 WorldPos;
        void main() {
            vec4 world = model * vec4(aPos, 0.0, 1.0);
            gl_Position = projection * world;
            TexCoord = aPos;
            WorldPos = world.xy;
        }
        )";

        const char* iconFShaderCode = R"(
        in vec2 TexCoord;
        in vec2 WorldPos;
        out vec4 FragColor;
        uniform sampler2D imageSampler;
        uniform vec4 tintColor;
        // 1 for DrawImage: the picture's own colours, times the tint.
        uniform int inColour;
        void main() {
            vec4 texColor = texture(imageSampler, TexCoord);
            // An icon is a template shape: its alpha blends the tintColor.
            vec3 color = inColour == 1 ? texColor.rgb * tintColor.rgb : tintColor.rgb;
            FragColor = vec4(color, texColor.a * tintColor.a * ClipCoverage(WorldPos));
        }
        )";

        // DrawCurve's strip: each vertex is a point of the stroke's outline,
        // how far it stands across from the middle line (positive on one side,
        // negative on the other) and how far along the curve it is, both in
        // points. Both are interpolated, so a fragment knows its distance from
        // the middle line and its place along the curve without a search.
        const char* curveVShaderCode = R"(
        #version 330 core
        layout (location = 0) in vec4 vertex; // <vec2 position, float across, float along>
        uniform mat4 projection;
        out vec2 WorldPos;
        out float Across;
        out float Along;
        void main() {
            gl_Position = projection * vec4(vertex.xy, 0.0, 1.0);
            WorldPos = vertex.xy;
            Across = vertex.z;
            Along = vertex.w;
        }
        )";

        // The stroke's coverage, as a panel's edge is worked out: the
        // fragment's distance outside the stroke, over a physical pixel,
        // centred on the edge. Outside is the larger of how far it is past
        // the stroke's half width across, past either end along, and, dashed,
        // past the dash it is nearest; a dash's ends are square, as the
        // stroke's are.
        const char* curveFShaderCode = R"(
        in vec2 WorldPos;
        in float Across;
        in float Along;
        out vec4 FragColor;
        uniform vec4 color;
        uniform float halfWidth;
        uniform float curveLength;
        uniform float dashLength;
        uniform float gapLength;
        uniform float dashPhase;
        void main() {
            float fw = 1.0 / max(pixelScale, 1.0);
            float distance = max(abs(Across) - halfWidth, max(-Along, Along - curveLength));
            if (dashLength > 0.0)
            {
                float period = dashLength + gapLength;
                float inPeriod = mod(Along - dashPhase, period);
                float dashMiddle = dashLength * 0.5;
                // The nearest dash is this period's or the next one's.
                float fromMiddle = min(abs(inPeriod - dashMiddle), abs(inPeriod - period - dashMiddle));
                distance = max(distance, fromMiddle - dashMiddle);
            }
            float alpha = clamp(0.5 - distance / fw, 0.0, 1.0) * ClipCoverage(WorldPos);
            if (alpha <= 0.0)
            {
                discard;
            }
            FragColor = vec4(color.rgb, color.a * alpha);
        }
        )";

        const char* vShaderCode = R"(
        #version 330 core
        layout (location = 0) in vec2 aPos;
        uniform mat4 projection;
        uniform mat4 model;
        out vec2 TexCoord;
        out vec2 WorldPos;
        void main() {
            vec4 world = model * vec4(aPos, 0.0, 1.0);
            gl_Position = projection * world;
            TexCoord = aPos;
            WorldPos = world.xy;
        }
        )";

        const char* fShaderCode = R"(
        in vec2 TexCoord;
        in vec2 WorldPos;
        out vec4 FragColor;
        uniform vec4 color;
        uniform vec2 dimensions;
        uniform float radius;
        // The corner's profile and smoothing, as RoundedRectDistance reads them.
        uniform float cornerSmoothing;
        uniform float borderWidth;
        uniform vec4 borderColor;
        uniform float invertMask;
        uniform float glowWidth;
        // A drop shadow: with it above zero, the quad is the shape grown by
        // this much on every side, and what is drawn is the shape itself
        // blurred over that width, `color` at full strength well inside it
        // and nothing at its blurred edge.
        uniform float shadowBlur;
        // A colour picker's field, filling the shape in place of `color`:
        // 1, the square of the hue in `color` — white to it left to right,
        // and to black top to bottom; 2, every hue left to right; 3, `color`
        // from transparent to opaque left to right, over a checkerboard; 4,
        // `color` at its own alpha over that checkerboard.
        uniform float colorField;
        // A vertical gradient: with it active, the fill is `color` at the
        // panel's top edge and `gradientColor` at its bottom, eased between
        // by a Gaussian rising to the bottom edge: exp(-4 (1 - t)^2), shifted
        // and scaled to run from 0 to 1. It leaves the top almost flat with a
        // long soft tail and arrives flat at the bottom, so neither end shows
        // as a line. Worked out per fragment, so it has no bands to meet on
        // the pixel grid.
        uniform vec4 gradientColor;
        uniform float gradientActive;

        // Two colours in one pixel, `secondShare` of it the second's: each is
        // weighed by its own alpha, so a colour that is transparent gives the
        // pixel none of its hue. Mixed a channel at a time instead, a border
        // sharing a pixel with a fill of no alpha was darkened toward that
        // fill's black, and a stroke thinner than a pixel shares every pixel
        // it has: a 0.5 point outline round nothing was drawn at a quarter of
        // its colour along a straight edge and at half where a corner's curve
        // carried it off the pixel grid, while the same outline round an
        // opaque fill kept half all the way round.
        vec4 MixByAlpha(vec4 first, vec4 second, float secondShare)
        {
            float mixedAlpha = mix(first.a, second.a, secondShare);
            if (mixedAlpha <= 0.0)
            {
                return vec4(0.0);
            }
            vec3 mixedColor = mix(first.rgb * first.a, second.rgb * second.a, secondShare) / mixedAlpha;
            return vec4(mixedColor, mixedAlpha);
        }

        void main() {
            // Expand margin to safely render anti-aliasing geometric curves
            float margin = 2.0;
            vec2 expandedDim = dimensions + vec2(margin * 2.0);
            vec2 pixelPos = TexCoord * expandedDim - vec2(margin);
            
            vec2 center = dimensions * 0.5;

            vec4 fillColor = color;
            if (gradientActive > 0.5)
            {
                float progress = clamp(pixelPos.y / max(dimensions.y, 1e-4), 0.0, 1.0);
                const float gaussianSharpness = 4.0;
                float distanceFromBottom = 1.0 - progress;
                float floorValue = exp(-gaussianSharpness);
                float easedProgress = (exp(-gaussianSharpness * distanceFromBottom * distanceFromBottom) - floorValue) / (1.0 - floorValue);
                fillColor = mix(color, gradientColor, easedProgress);
            }
            
            if (colorField > 0.5)
            {
                vec2 fieldPosition = clamp(pixelPos / max(dimensions, vec2(1e-4)), 0.0, 1.0);
                vec3 fieldColor;
                if (colorField < 1.5)
                {
                    fieldColor = mix(vec3(1.0), fillColor.rgb, fieldPosition.x) * (1.0 - fieldPosition.y);
                }
                else if (colorField < 2.5)
                {
                    vec3 hueOffsets = vec3(0.0, 4.0, 2.0);
                    fieldColor = clamp(abs(mod(fieldPosition.x * 6.0 + hueOffsets, 6.0) - 3.0) - 1.0, 0.0, 1.0);
                }
                else
                {
                    const float checkerCellSize = 4.0;
                    vec2 checkerCell = floor(pixelPos / checkerCellSize);
                    float isLightCell = mod(checkerCell.x + checkerCell.y, 2.0);
                    vec3 checkerColor = mix(vec3(0.8), vec3(1.0), isLightCell);
                    // 3 fades the colour in across the strip; 4 lays it over
                    // the checkerboard at its own alpha, a swatch.
                    float coverage = colorField < 3.5 ? fieldPosition.x : fillColor.a;
                    fieldColor = mix(checkerColor, fillColor.rgb, coverage);
                }
                fillColor = vec4(fieldColor, 1.0);
            }

            float fw = 1.0 / max(pixelScale, 1.0);
            float distance = RoundedRectDistance(pixelPos - center, center, radius, cornerSmoothing);
            
            // Exact linear coverage for razor sharp physical arrays without bleed
            float alpha = clamp(0.5 - distance / fw, 0.0, 1.0);

            // Whatever this fragment ends up as, the rounded clip keeps only
            // this much of it.
            float clipCoverage = ClipCoverage(WorldPos);
            if (clipCoverage <= 0.0)
            {
                discard;
            }

            if (shadowBlur > 0.0)
            {
                // Measured from the shape the caller asked for, the quad's
                // own rect shrunk back by the blur, and eased from full
                // strength `shadowBlur` inside its edge to nothing as far
                // outside, so neither end of the falloff shows as a line.
                vec2 shapeHalfSize = max(center - vec2(shadowBlur), vec2(0.0));
                float shapeRadius = min(radius, min(shapeHalfSize.x, shapeHalfSize.y));
                float shapeDistance = RoundedRectDistance(pixelPos - center, shapeHalfSize, shapeRadius, cornerSmoothing);
                float shadowCoverage = 1.0 - smoothstep(-shadowBlur, shadowBlur, shapeDistance);
                float shadowAlpha = fillColor.a * shadowCoverage * clipCoverage;
                if (shadowAlpha <= 0.0)
                {
                    discard;
                }
                FragColor = vec4(fillColor.rgb, shadowAlpha);
                return;
            }

            if (glowWidth > 0.0)
            {
                // Inner glow: `color` is the glow and `borderWidth` how far
                // inside the edge it starts. Its strength falls off with the
                // depth past that line, squared so it is bright at the edge and
                // dies away softly rather than ending in a visible ramp. The
                // ring outside the inset line is left alone, so a border under
                // it is not painted over, and the line itself is anti-aliased
                // the way a panel's edge is.
                //
                // The depth is measured from a rounder copy of the shape than
                // the one that clips it. Every contour inside a rounded rect
                // has a corner radius smaller than the edge's by its depth, so
                // a glow deeper than the radius drew contours that came to a
                // point: a crease running in from each corner. Measured from a
                // corner at least 1.5 times the glow's width, even the deepest
                // contour stays round, while the edge itself, and so where the
                // glow meets the shape, is still the shape's own.
                float insetDistance = distance + borderWidth;
                float insetCoverage = clamp(0.5 - insetDistance / fw, 0.0, 1.0);
                vec2 insetHalfSize = max(center - vec2(borderWidth), vec2(0.0));
                float falloffRadius = min(max(radius - borderWidth, glowWidth * 1.5), min(insetHalfSize.x, insetHalfSize.y));
                float falloffDistance = RoundedRectDistance(pixelPos - center, insetHalfSize, falloffRadius, cornerSmoothing);
                float depthPastInset = max(-falloffDistance, 0.0);
                float falloff = 1.0 - clamp(depthPastInset / glowWidth, 0.0, 1.0);
                float glowAlpha = fillColor.a * falloff * falloff * insetCoverage * clipCoverage;
                if (glowAlpha <= 0.0)
                {
                    discard;
                }
                FragColor = vec4(fillColor.rgb, glowAlpha);
                return;
            }

            if (invertMask > 0.5) {
                // Inverse fill: paint everything OUTSIDE the rounded rect (plus
                // the border ring) and leave the interior transparent. Content
                // rendered as a plain rect underneath is masked back into the
                // exact same squircle shape as a normal panel.
                float innerDistance = distance + borderWidth;
                float innerAlpha = clamp(0.5 - innerDistance / fw, 0.0, 1.0);
                float holeAlpha = 1.0 - innerAlpha;
                if (holeAlpha <= 0.0) discard;

                vec4 blendedColor = mix(fillColor, borderColor, alpha);
                FragColor = vec4(blendedColor.rgb, blendedColor.a * holeAlpha * clipCoverage);
                return;
            }

            if (alpha <= 0.0) discard;

            if (borderWidth > 0.0) {
                float innerDistance = distance + borderWidth;
                float innerAlpha = clamp(0.5 - innerDistance / fw, 0.0, 1.0);
                
                vec4 blendedColor = MixByAlpha(borderColor, fillColor, innerAlpha);
                FragColor = vec4(blendedColor.rgb, blendedColor.a * alpha * clipCoverage);
            } else {
                FragColor = vec4(fillColor.rgb, fillColor.a * alpha * clipCoverage);
            }
        }
        )";

        GLuint compileShader(GLuint type, const char* source) {
            GLuint shader = glCreateShader(type);
            glShaderSource(shader, 1, &source, nullptr);
            glCompileShader(shader);
            int success;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
            if (!success) {
                char infoLog[512];
                glGetShaderInfoLog(shader, 512, nullptr, infoLog);
                std::cerr << "GUI SHADER COMPILATION FAILED\n" << infoLog << "\n";
            }
            return shader;
        }

        // A fragment shader is the shared header followed by its own body.
        GLuint compileFragmentShader(const char* body)
        {
            GLuint shader = glCreateShader(GL_FRAGMENT_SHADER);
            const char* sources[2] = {fragmentHeaderCode, body};
            glShaderSource(shader, 2, sources, nullptr);
            glCompileShader(shader);
            int success = 0;
            glGetShaderiv(shader, GL_COMPILE_STATUS, &success);
            if (!success)
            {
                char infoLog[512];
                glGetShaderInfoLog(shader, 512, nullptr, infoLog);
                std::cerr << "GUI SHADER COMPILATION FAILED\n" << infoLog << "\n";
            }
            return shader;
        }

        ClipUniforms findClipUniforms(GLuint program)
        {
            ClipUniforms uniforms;
            uniforms.pixelScale = glGetUniformLocation(program, "pixelScale");
            uniforms.rect = glGetUniformLocation(program, "clipRect");
            uniforms.radius = glGetUniformLocation(program, "clipRadius");
            uniforms.smoothing = glGetUniformLocation(program, "clipSmoothing");
            uniforms.active = glGetUniformLocation(program, "clipActive");
            return uniforms;
        }

        // Called after glUseProgram by every draw, with that program's uniforms.
        void applyClipUniforms(const ClipUniforms& uniforms)
        {
            float pixelScale = (s_width > 0) ? (float)s_fbWidth / (float)s_width : 1.0f;
            glUniform1f(uniforms.pixelScale, pixelScale);
            glUniform4f(uniforms.rect, s_roundedClip.x, s_roundedClip.y, s_roundedClip.w, s_roundedClip.h);
            glUniform1f(uniforms.radius, s_roundedClip.radius);
            glUniform1f(uniforms.smoothing, s_roundedClip.smoothing);
            glUniform1f(uniforms.active, s_roundedClip.active ? 1.0f : 0.0f);
        }
    }

    Corner::Corner(float radius)
        : profile(s_defaultCornerProfile), radius(radius), smoothing(s_defaultCornerSmoothing)
    {
    }

    Corner::Corner(Profile profile, float radius, float smoothing)
        : profile(profile), radius(radius), smoothing(smoothing)
    {
    }

    Corner SmoothCorner(float radius, float smoothing)
    {
        return Corner(Corner::Profile::Smooth, radius, smoothing);
    }

    Corner SuperellipseCorner(float radius)
    {
        return Corner(Corner::Profile::Superellipse, radius, 0.0f);
    }

    void SetDefaultCorner(Corner::Profile profile, float smoothing)
    {
        s_defaultCornerProfile = profile;
        s_defaultCornerSmoothing = smoothing;
    }

    Corner::Profile GetDefaultCornerProfile()
    {
        return s_defaultCornerProfile;
    }

    float GetDefaultCornerSmoothing()
    {
        return s_defaultCornerSmoothing;
    }

    void Init(const std::string& defaultFontPath, float defaultFontSize) {
        GLuint vertex = compileShader(GL_VERTEX_SHADER, vShaderCode);
        GLuint fragment = compileFragmentShader(fShaderCode);
        guiShader = glCreateProgram();
        glAttachShader(guiShader, vertex);
        glAttachShader(guiShader, fragment);
        glLinkProgram(guiShader);
        glDeleteShader(vertex);
        glDeleteShader(fragment);
        
        GLuint tVertex = compileShader(GL_VERTEX_SHADER, textVShaderCode);
        GLuint tFragment = compileFragmentShader(textFShaderCode);
        textShader = glCreateProgram();
        glAttachShader(textShader, tVertex);
        glAttachShader(textShader, tFragment);
        glLinkProgram(textShader);
        glDeleteShader(tVertex);
        glDeleteShader(tFragment);

        GLuint iVertex = compileShader(GL_VERTEX_SHADER, iconVShaderCode);
        GLuint iFragment = compileFragmentShader(iconFShaderCode);
        iconShader = glCreateProgram();
        glAttachShader(iconShader, iVertex);
        glAttachShader(iconShader, iFragment);
        glLinkProgram(iconShader);
        glDeleteShader(iVertex);
        glDeleteShader(iFragment);

        GLuint cVertex = compileShader(GL_VERTEX_SHADER, curveVShaderCode);
        GLuint cFragment = compileFragmentShader(curveFShaderCode);
        curveShader = glCreateProgram();
        glAttachShader(curveShader, cVertex);
        glAttachShader(curveShader, cFragment);
        glLinkProgram(curveShader);
        glDeleteShader(cVertex);
        glDeleteShader(cFragment);

        // Cache Uniform Locations
        loc_proj_gui = glGetUniformLocation(guiShader, "projection");
        loc_model_gui = glGetUniformLocation(guiShader, "model");
        loc_color_gui = glGetUniformLocation(guiShader, "color");
        loc_dim_gui = glGetUniformLocation(guiShader, "dimensions");
        loc_rad_gui = glGetUniformLocation(guiShader, "radius");
        loc_smoothing_gui = glGetUniformLocation(guiShader, "cornerSmoothing");
        loc_borderWidth_gui = glGetUniformLocation(guiShader, "borderWidth");
        loc_borderColor_gui = glGetUniformLocation(guiShader, "borderColor");
        loc_invert_gui = glGetUniformLocation(guiShader, "invertMask");
        loc_glowWidth_gui = glGetUniformLocation(guiShader, "glowWidth");
        loc_shadowBlur_gui = glGetUniformLocation(guiShader, "shadowBlur");
        loc_colorField_gui = glGetUniformLocation(guiShader, "colorField");
        loc_gradientColor_gui = glGetUniformLocation(guiShader, "gradientColor");
        loc_gradientActive_gui = glGetUniformLocation(guiShader, "gradientActive");
        
        loc_proj_txt = glGetUniformLocation(textShader, "projection");
        loc_color_txt = glGetUniformLocation(textShader, "textColor");
        
        loc_proj_icon = glGetUniformLocation(iconShader, "projection");
        loc_model_icon = glGetUniformLocation(iconShader, "model");
        loc_tint_icon = glGetUniformLocation(iconShader, "tintColor");
        loc_in_colour_icon = glGetUniformLocation(iconShader, "inColour");

        s_guiClipUniforms = findClipUniforms(guiShader);
        s_textClipUniforms = findClipUniforms(textShader);
        s_iconClipUniforms = findClipUniforms(iconShader);

        loc_proj_curve = glGetUniformLocation(curveShader, "projection");
        loc_color_curve = glGetUniformLocation(curveShader, "color");
        loc_halfWidth_curve = glGetUniformLocation(curveShader, "halfWidth");
        loc_length_curve = glGetUniformLocation(curveShader, "curveLength");
        loc_dashLength_curve = glGetUniformLocation(curveShader, "dashLength");
        loc_gapLength_curve = glGetUniformLocation(curveShader, "gapLength");
        loc_dashPhase_curve = glGetUniformLocation(curveShader, "dashPhase");
        s_curveClipUniforms = findClipUniforms(curveShader);

        // Unit Quad
        float vertices[] = {
            0.0f, 1.0f,  // Bottom left
            1.0f, 0.0f,  // Top right
            0.0f, 0.0f,  // Top left
            
            0.0f, 1.0f,  // Bottom left
            1.0f, 1.0f,  // Bottom right
            1.0f, 0.0f   // Top right
        };
        
        glGenVertexArrays(1, &guiVAO);
        glGenBuffers(1, &guiVBO);
        
        glBindVertexArray(guiVAO);
        glBindBuffer(GL_ARRAY_BUFFER, guiVBO);
        glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_STATIC_DRAW);
        glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 2 * sizeof(float), (void*)0);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);

        // Font Quad VAO/VBO
        glGenVertexArrays(1, &fontVAO);
        glGenBuffers(1, &fontVBO);
        glBindVertexArray(fontVAO);
        glBindBuffer(GL_ARRAY_BUFFER, fontVBO);
        // We will orphan this buffer in DrawText, so size isn't fixed here.
        glBufferData(GL_ARRAY_BUFFER, 0, NULL, GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), 0);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);

        // The curve's strip, orphaned and filled by every DrawCurve.
        glGenVertexArrays(1, &curveVAO);
        glGenBuffers(1, &curveVBO);
        glBindVertexArray(curveVAO);
        glBindBuffer(GL_ARRAY_BUFFER, curveVBO);
        glBufferData(GL_ARRAY_BUFFER, 0, NULL, GL_DYNAMIC_DRAW);
        glVertexAttribPointer(0, 4, GL_FLOAT, GL_FALSE, 4 * sizeof(float), 0);
        glEnableVertexAttribArray(0);
        glBindVertexArray(0);

        if (!defaultFontPath.empty()) {
            LoadFont(defaultFontPath, defaultFontSize);
        }
    }

    void Shutdown() {
        glDeleteVertexArrays(1, &guiVAO);
        glDeleteBuffers(1, &guiVBO);
        glDeleteVertexArrays(1, &curveVAO);
        glDeleteBuffers(1, &curveVBO);
        glDeleteProgram(guiShader);
        glDeleteProgram(textShader);
        glDeleteProgram(iconShader);
        glDeleteProgram(curveShader);

        if (s_handCursor) glfwDestroyCursor(s_handCursor);
        if (s_arrowCursor) glfwDestroyCursor(s_arrowCursor);
        if (s_ibeamCursor) glfwDestroyCursor(s_ibeamCursor);
        s_handCursor = nullptr;
        s_arrowCursor = nullptr;
        s_ibeamCursor = nullptr;
    }

    void SetTextSelectionColor(glm::vec4 color)
    {
        s_textSelectionColor = color;
    }

    void SetWindowSizeLimits(void* window, int minW, int minH) {
        s_window = static_cast<GLFWwindow*>(window);
#ifndef __APPLE__
        // GLFW takes the limits in pixels where it does not count in points
        // (windows-port.md D7); the caller's are points.
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        glfwGetWindowContentScale(s_window, &scaleX, &scaleY);
        minW = static_cast<int>(std::lround(minW * scaleX));
        minH = static_cast<int>(std::lround(minH * scaleY));
#endif
        glfwSetWindowSizeLimits(s_window, minW, minH, GLFW_DONT_CARE, GLFW_DONT_CARE);
        
        if (!s_handCursor) s_handCursor = glfwCreateStandardCursor(GLFW_HAND_CURSOR);
        if (!s_arrowCursor) s_arrowCursor = glfwCreateStandardCursor(GLFW_ARROW_CURSOR);
        if (!s_ibeamCursor) s_ibeamCursor = glfwCreateStandardCursor(GLFW_IBEAM_CURSOR);
    }

    double PointerX()
    {
        return s_mouseX;
    }

    double PointerY()
    {
        return s_mouseY;
    }

    bool IsLeftMouseDown()
    {
        return s_leftDown;
    }

    bool WasLeftMousePressed()
    {
        return s_leftDown && !s_wasLeftDown;
    }

    void SetInputSourcePointer(int source, double mouseX, double mouseY, bool leftMouseDown)
    {
        if (source == s_currentInputSource)
        {
            s_mouseX = mouseX;
            s_mouseY = mouseY;
            s_wasLeftDown = s_leftDown;
            s_leftDown = leftMouseDown;
            if (s_leftDown && !s_wasLeftDown)
            {
                s_mouseDownX = mouseX;
                s_mouseDownY = mouseY;
            }
            return;
        }
        InputSourceState& state = s_inputSources[source == SecondInputSource ? 1 : 0];
        state.mouseX = mouseX;
        state.mouseY = mouseY;
        state.wasLeftDown = state.leftDown;
        state.leftDown = leftMouseDown;
        if (state.leftDown && !state.wasLeftDown)
        {
            state.mouseDownX = mouseX;
            state.mouseDownY = mouseY;
        }
    }

    void BeginInputSource(int source)
    {
        if (source == s_currentInputSource)
        {
            return;
        }
        InputSourceState& saved = s_inputSources[s_currentInputSource];
        saved = {s_mouseX, s_mouseY, s_mouseDownX, s_mouseDownY, s_leftDown, s_wasLeftDown, s_scrollDeltaY};
        const InputSourceState& loaded = s_inputSources[source == SecondInputSource ? 1 : 0];
        s_mouseX = loaded.mouseX;
        s_mouseY = loaded.mouseY;
        s_mouseDownX = loaded.mouseDownX;
        s_mouseDownY = loaded.mouseDownY;
        s_leftDown = loaded.leftDown;
        s_wasLeftDown = loaded.wasLeftDown;
        s_scrollDeltaY = loaded.scrollDeltaY;
        s_currentInputSource = (source == SecondInputSource) ? SecondInputSource : BaseInputSource;
    }

    void EndInputSource()
    {
        BeginInputSource(BaseInputSource);
    }

    void BeginFrame(int screenWidth, int screenHeight, int fbWidth, int fbHeight, double mouseX, double mouseY, bool leftMouseDown) {
        // Every frame starts in the default font, whatever the last one ended in.
        s_currentFont = 0;
        // And unturned, whatever the last one left turned.
        s_rotation = glm::mat4(1.0f);
        // A frame is begun in the base source.
        EndInputSource();
        s_width = screenWidth;
        s_height = screenHeight;
        s_fbWidth = fbWidth;
        s_fbHeight = fbHeight;
        s_mouseX = mouseX;
        s_mouseY = mouseY;
        s_wasLeftDown = s_leftDown;
        s_leftDown = leftMouseDown;

        if (s_leftDown && !s_wasLeftDown) {
            s_mouseDownX = mouseX;
            s_mouseDownY = mouseY;
        }

        // Last frame's layers are this frame's to ask.
        s_layerPlaces.swap(s_nextLayerPlaces);
        s_nextLayerPlaces.clear();
        s_coveredRects.swap(s_nextCoveredRects);
        s_nextCoveredRects.clear();
        s_openLayers.clear();
        s_layersOpened = 0;

        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_DEPTH_TEST);
    }

    CursorShape GetCursorShape()
    {
        return s_cursorShape;
    }

    void SetCursorShapeElsewhere(CursorShape shape)
    {
        s_cursorShapeElsewhere = shape;
    }

    void EndFrame() {
        s_cursorShape = s_anyInputHovered ? CursorShape::IBeam
                                          : (s_anyButtonHovered ? CursorShape::Hand : CursorShape::Arrow);
        if (s_window) {
            CursorShape shown = s_cursorShape == CursorShape::Arrow ? s_cursorShapeElsewhere : s_cursorShape;
            if (shown == CursorShape::IBeam) {
                glfwSetCursor(s_window, s_ibeamCursor);
            } else if (shown == CursorShape::Hand) {
                glfwSetCursor(s_window, s_handCursor);
            } else {
                glfwSetCursor(s_window, s_arrowCursor);
            }
        }
        s_anyButtonHovered = false;
        s_anyInputHovered = false;
        s_widgetRects.swap(s_nextWidgetRects);
        s_nextWidgetRects.clear();

        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
        EndInputSource();
        s_scrollDeltaY = 0;
        s_inputSources[SecondInputSource].scrollDeltaY = 0;
        s_enterPressed = false;
        s_lastFrameStats = s_frameStats;
        s_frameStats = FrameStats();
    }

    const FrameStats& LastFrameStats()
    {
        return s_lastFrameStats;
    }

    void BeginOverlay()
    {
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        glDisable(GL_DEPTH_TEST);
    }

    void EndOverlay()
    {
        glDisable(GL_BLEND);
        glEnable(GL_DEPTH_TEST);
    }

    static void DrawPanelInternal(float x, float y, float w, float h, glm::vec4 color, Corner corner, float borderWidth, glm::vec4 borderColor, float invertMask, float glowWidth,
                                  bool isGradient = false, glm::vec4 gradientColor = glm::vec4(0.0f), float shadowBlur = 0.0f,
                                  float colorField = 0.0f) {
        float scaleX = (s_width > 0) ? (float)s_fbWidth / (float)s_width : 1.0f;
        float scaleY = (s_height > 0) ? (float)s_fbHeight / (float)s_height : 1.0f;

        // Snap to exact physical pixels
        x = std::round(x * scaleX) / scaleX;
        y = std::round(y * scaleY) / scaleY;
        w = std::round(w * scaleX) / scaleX;
        h = std::round(h * scaleY) / scaleY;

        // A stroke is whole physical pixels as well, and never less than one,
        // as a browser draws a border. Left at its width in points, a 0.5
        // point stroke was half a pixel on a 1x display: the shader gave the
        // edge's pixel half its colour, so every outline was drawn at half
        // strength there and at full strength on a 2x display, and round a
        // corner, where the curve leaves the pixel grid, that half was shared
        // between two pixels and the line broke up. An inner glow's inset
        // rides in the same number and is snapped with it, so a glow that
        // starts inside a border still starts where the border ends.
        if (borderWidth > 0.0f)
        {
            borderWidth = std::max(std::round(borderWidth * scaleX), 1.0f) / scaleX;
        }

        if (s_scrollRect.active) {
            // CPU-side culling to avoid massive gl buffer submission lag
            if (y > s_scrollRect.y + s_scrollRect.h || y + h < s_scrollRect.y)
            {
                ++s_frameStats.culledPanels;
                return;
            }
        }

        ++s_frameStats.panels;
        glUseProgram(guiShader);

        glm::mat4 projection = Projection();

        float margin = 2.0f; // Match physical padding expansion from shader
        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, glm::vec3(x - margin, y - margin, 0.0f));
        model = glm::scale(model, glm::vec3(w + margin * 2.0f, h + margin * 2.0f, 1.0f));

        glUniformMatrix4fv(loc_proj_gui, 1, GL_FALSE, glm::value_ptr(projection));
        glUniformMatrix4fv(loc_model_gui, 1, GL_FALSE, glm::value_ptr(model));
        glUniform4fv(loc_color_gui, 1, glm::value_ptr(color));
        glUniform2f(loc_dim_gui, w, h);
        glUniform1f(loc_rad_gui, corner.radius);
        glUniform1f(loc_smoothing_gui, ShaderSmoothing(corner));
        glUniform1f(loc_borderWidth_gui, borderWidth);
        glUniform4fv(loc_borderColor_gui, 1, glm::value_ptr(borderColor));
        applyClipUniforms(s_guiClipUniforms);
        glUniform1f(loc_invert_gui, invertMask);
        glUniform1f(loc_glowWidth_gui, glowWidth);
        glUniform1f(loc_shadowBlur_gui, shadowBlur);
        glUniform1f(loc_colorField_gui, colorField);
        glUniform4fv(loc_gradientColor_gui, 1, glm::value_ptr(gradientColor));
        glUniform1f(loc_gradientActive_gui, isGradient ? 1.0f : 0.0f);

        glBindVertexArray(guiVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
    }

    void DrawPanel(float x, float y, float w, float h, glm::vec4 color, Corner corner, float borderWidth, glm::vec4 borderColor) {
        DrawPanelInternal(x, y, w, h, color, corner, borderWidth, borderColor, 0.0f, 0.0f);
    }

    void DrawPanelHole(float x, float y, float w, float h, glm::vec4 color, Corner corner, float borderWidth, glm::vec4 borderColor) {
        DrawPanelInternal(x, y, w, h, color, corner, borderWidth, borderColor, 1.0f, 0.0f);
    }

    void DrawInnerGlow(float x, float y, float w, float h, glm::vec4 glowColor, float glowWidth, Corner corner, float inset)
    {
        // The shader reads a positive glow width as "draw the glow, not the
        // panel", so a width of zero would draw a plain panel in the glow colour.
        if (glowWidth <= 0.0f)
        {
            return;
        }
        // The inset rides in the border width: in glow mode the shader measures
        // the glow from that line inwards and leaves the ring outside it alone.
        DrawPanelInternal(x, y, w, h, glowColor, corner, inset, glm::vec4(0.0f), 0.0f, glowWidth);
    }

    void DrawDropShadow(float x, float y, float w, float h, glm::vec4 shadowColor, float blur, float offsetY, Corner corner)
    {
        if (blur <= 0.0f)
        {
            DrawPanel(x, y + offsetY, w, h, shadowColor, corner);
            return;
        }
        // The quad is grown by the blur on every side, so the falloff outside
        // the shape has room; the shader shrinks it back to measure from.
        DrawPanelInternal(x - blur, y + offsetY - blur, w + (blur * 2.0f), h + (blur * 2.0f), shadowColor, corner, 0.0f,
                          glm::vec4(0.0f), 0.0f, 0.0f, false, glm::vec4(0.0f), blur);
    }

    void DrawSaturationValueField(float x, float y, float w, float h, glm::vec4 hueColor, Corner corner, float borderWidth,
                                  glm::vec4 borderColor)
    {
        DrawPanelInternal(x, y, w, h, hueColor, corner, borderWidth, borderColor, 0.0f, 0.0f, false, glm::vec4(0.0f), 0.0f,
                          1.0f);
    }

    void DrawHueStrip(float x, float y, float w, float h, Corner corner, float borderWidth, glm::vec4 borderColor)
    {
        DrawPanelInternal(x, y, w, h, glm::vec4(1.0f), corner, borderWidth, borderColor, 0.0f, 0.0f, false, glm::vec4(0.0f),
                          0.0f, 2.0f);
    }

    void DrawAlphaStrip(float x, float y, float w, float h, glm::vec4 opaqueColor, Corner corner, float borderWidth,
                        glm::vec4 borderColor)
    {
        DrawPanelInternal(x, y, w, h, opaqueColor, corner, borderWidth, borderColor, 0.0f, 0.0f, false, glm::vec4(0.0f),
                          0.0f, 3.0f);
    }

    void DrawColorSwatch(float x, float y, float w, float h, glm::vec4 color, Corner corner, float borderWidth,
                         glm::vec4 borderColor)
    {
        DrawPanelInternal(x, y, w, h, color, corner, borderWidth, borderColor, 0.0f, 0.0f, false, glm::vec4(0.0f), 0.0f,
                          4.0f);
    }

    void DrawGradientVertical(float x, float y, float w, float h, glm::vec4 topColor, glm::vec4 bottomColor)
    {
        if (h <= 0.0f || w <= 0.0f)
        {
            return;
        }
        DrawPanelInternal(x, y, w, h, topColor, 0.0f, 0.0f, glm::vec4(0.0f), 0.0f, 0.0f, true, bottomColor);
    }

    void DrawSeparatorHorizontal(float x, float y, float w, float thickness, glm::vec4 color) {
        DrawPanel(x, y, w, thickness, color);
    }

    void DrawSeparatorVertical(float x, float y, float h, float thickness, glm::vec4 color) {
        DrawPanel(x, y, thickness, h, color);
    }

    namespace
    {
        glm::vec2 CubicPoint(glm::vec2 start, glm::vec2 startHandle, glm::vec2 endHandle, glm::vec2 end, float t)
        {
            float u = 1.0f - t;
            return (u * u * u) * start + (3.0f * u * u * t) * startHandle + (3.0f * u * t * t) * endHandle +
                   (t * t * t) * end;
        }

        // How far apart, in points, the curve is sampled at most: its chords
        // then stand off the true curve by a small fraction of a pixel for
        // any bend a node's edge makes.
        constexpr float kCurveSampleSpacing = 3.0f;
        constexpr int kMostCurveSegments = 512;
    }

    // The curve is cut into chords at even steps of t, a few points long, and
    // the stroke is a strip along them: two vertices at each sample, standing
    // out on either side along the curve's normal there, far enough for the
    // stroke and the pixel its edge fades over, and one more pair past each
    // end, along the end's direction, for the end's fade. The shader measures
    // every fragment by the across and along it is handed, so the strip's own
    // edges never show; a chord's joint with the next is shared, so there is
    // no gap and no overlap at it.
    void DrawCurve(glm::vec2 start, glm::vec2 startHandle, glm::vec2 endHandle, glm::vec2 end, float width,
                   glm::vec4 color, float dashLength, float gapLength, float dashPhase)
    {
        if (width <= 0.0f || color.a <= 0.0f)
        {
            return;
        }

        float pixelScale = (s_width > 0) ? (float)s_fbWidth / (float)s_width : 1.0f;
        float onePixel = 1.0f / std::max(pixelScale, 1.0f);
        float halfWidth = std::max(width, onePixel) * 0.5f;
        float reach = halfWidth + onePixel;

        if (s_scrollRect.active)
        {
            float top = std::min(std::min(start.y, startHandle.y), std::min(endHandle.y, end.y)) - reach;
            float bottom = std::max(std::max(start.y, startHandle.y), std::max(endHandle.y, end.y)) + reach;
            if (top > s_scrollRect.y + s_scrollRect.h || bottom < s_scrollRect.y)
            {
                return;
            }
        }

        float controlLength = glm::length(startHandle - start) + glm::length(endHandle - startHandle) +
                              glm::length(end - endHandle);
        if (controlLength <= 0.0f)
        {
            return;
        }
        int segments = std::clamp((int)std::ceil(controlLength / kCurveSampleSpacing), 1, kMostCurveSegments);

        static std::vector<glm::vec2> points;
        static std::vector<float> alongs;
        points.clear();
        alongs.clear();
        float along = 0.0f;
        for (int index = 0; index <= segments; ++index)
        {
            glm::vec2 point = CubicPoint(start, startHandle, endHandle, end, (float)index / (float)segments);
            if (index > 0)
            {
                along += glm::length(point - points.back());
            }
            points.push_back(point);
            alongs.push_back(along);
        }
        float curveLength = along;

        // The direction at each sample: from the sample before it to the one
        // after, or from the nearest that is not on top of it. A handle laid
        // on its end gives the cubic no derivative there, and this asks none.
        auto directionAt = [](int index) -> glm::vec2
        {
            int last = (int)points.size() - 1;
            for (int spread = 1; spread <= last; ++spread)
            {
                glm::vec2 difference = points[std::min(index + spread, last)] - points[std::max(index - spread, 0)];
                float length = glm::length(difference);
                if (length > 1e-5f)
                {
                    return difference / length;
                }
            }
            return glm::vec2(1.0f, 0.0f);
        };

        static std::vector<float> vertices;
        vertices.clear();
        auto addPair = [](glm::vec2 point, glm::vec2 direction, float standOff, float alongHere)
        {
            glm::vec2 normal(-direction.y, direction.x);
            glm::vec2 left = point + normal * standOff;
            glm::vec2 right = point - normal * standOff;
            vertices.insert(vertices.end(), {left.x, left.y, standOff, alongHere, right.x, right.y, -standOff, alongHere});
        };

        glm::vec2 startDirection = directionAt(0);
        glm::vec2 endDirection = directionAt((int)points.size() - 1);
        addPair(points.front() - startDirection * reach, startDirection, reach, -reach);
        for (size_t index = 0; index < points.size(); ++index)
        {
            addPair(points[index], directionAt((int)index), reach, alongs[index]);
        }
        addPair(points.back() + endDirection * reach, endDirection, reach, curveLength + reach);

        ++s_frameStats.curves;
        glUseProgram(curveShader);
        glm::mat4 projection = Projection();
        glUniformMatrix4fv(loc_proj_curve, 1, GL_FALSE, glm::value_ptr(projection));
        glUniform4fv(loc_color_curve, 1, glm::value_ptr(color));
        glUniform1f(loc_halfWidth_curve, halfWidth);
        glUniform1f(loc_length_curve, curveLength);
        bool isDashed = dashLength > 0.0f && gapLength > 0.0f;
        glUniform1f(loc_dashLength_curve, isDashed ? dashLength : 0.0f);
        glUniform1f(loc_gapLength_curve, isDashed ? gapLength : 0.0f);
        glUniform1f(loc_dashPhase_curve, dashPhase);
        applyClipUniforms(s_curveClipUniforms);

        glBindVertexArray(curveVAO);
        glBindBuffer(GL_ARRAY_BUFFER, curveVBO);
        glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_DYNAMIC_DRAW);
        glDrawArrays(GL_TRIANGLE_STRIP, 0, (GLsizei)(vertices.size() / 4));
        glBindVertexArray(0);
    }

    void BeginLayer(const std::string& id)
    {
        ++s_frameStats.layers;
        s_openLayers.push_back(id);
        // The first opening in a frame is its place; one opened again keeps it.
        if (s_nextLayerPlaces.find(id) == s_nextLayerPlaces.end())
        {
            s_nextLayerPlaces[id] = ++s_layersOpened;
        }
    }

    void EndLayer()
    {
        if (!s_openLayers.empty())
        {
            s_openLayers.pop_back();
        }
    }

    bool IsPointerOver(float x, float y, float w, float h)
    {
        return s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + h &&
               IsPointForCurrentLayer(s_mouseX, s_mouseY);
    }

    void OccupyRect(float x, float y, float w, float h)
    {
        // The base layer is below everything, so covering for it hides nothing.
        if (s_openLayers.empty())
        {
            return;
        }
        s_nextCoveredRects.push_back({x, y, w, h, s_nextLayerPlaces[s_openLayers.back()]});
    }

    // Kept for IsOverWidget, cut to the scroll view it is drawn in.
    static void RecordWidgetRect(float x, float y, float w, float h)
    {
        float left = x;
        float top = y;
        float right = x + w;
        float bottom = y + h;
        if (s_scrollRect.active)
        {
            left = std::max(left, s_scrollRect.x);
            top = std::max(top, s_scrollRect.y);
            right = std::min(right, s_scrollRect.x + s_scrollRect.w);
            bottom = std::min(bottom, s_scrollRect.y + s_scrollRect.h);
        }
        if (right <= left || bottom <= top)
        {
            return;
        }
        s_nextWidgetRects.push_back({left, top, right - left, bottom - top});
    }

    bool IsOverWidget(float x, float y)
    {
        for (const WidgetRect& rect : s_widgetRects)
        {
            if (x >= rect.x && x <= rect.x + rect.w && y >= rect.y && y <= rect.y + rect.h)
            {
                return true;
            }
        }
        return false;
    }

    bool DrawButton(float x, float y, float w, float h, glm::vec4 color, glm::vec4 hoverColor, Corner corner, float borderWidth, glm::vec4 borderColor, bool* outHovered, bool affectsCursor) {
        RecordWidgetRect(x, y, w, h);
        bool isHovered = (s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + h) &&
                         IsPointForCurrentLayer(s_mouseX, s_mouseY);
        bool clickStartedInButton = (s_mouseDownX >= x && s_mouseDownX <= x + w && s_mouseDownY >= y && s_mouseDownY <= y + h) &&
                                    IsPointForCurrentLayer(s_mouseDownX, s_mouseDownY);
        if (s_scrollRect.active) {
            if (s_mouseX < s_scrollRect.x || s_mouseX > s_scrollRect.x + s_scrollRect.w ||
                s_mouseY < s_scrollRect.y || s_mouseY > s_scrollRect.y + s_scrollRect.h) {
                isHovered = false;
            }
            if (s_mouseDownX < s_scrollRect.x || s_mouseDownX > s_scrollRect.x + s_scrollRect.w ||
                s_mouseDownY < s_scrollRect.y || s_mouseDownY > s_scrollRect.y + s_scrollRect.h) {
                clickStartedInButton = false;
            }
        }
        if (isHovered && affectsCursor)
        {
            s_anyButtonHovered = true;
        }
        
        if (outHovered) *outHovered = isHovered;
        
        bool clicked = (isHovered && clickStartedInButton && s_wasLeftDown && !s_leftDown); // Trigger on release
        
        DrawPanel(x, y, w, h, isHovered ? hoverColor : color, corner, borderWidth, borderColor);

        return clicked;
    }

    bool DrawButtonWithText(float x, float y, float w, float h, const std::string& text, glm::vec4 color,
                            glm::vec4 hoverColor, glm::vec4 textColor, float scale, Corner corner,
                            float borderWidth, glm::vec4 borderColor, bool* outHovered, bool affectsCursor)
    {
        bool clicked = DrawButton(x, y, w, h, color, hoverColor, corner, borderWidth, borderColor, outHovered, affectsCursor);

        // Only text wider than the button itself is shortened: a button sized
        // to its label keeps all of it however little padding it gave it.
        std::vector<std::string> wrapped = WrapText(text, w, scale, TextWrapMode::Ellipsis);
        if (!wrapped.empty())
        {
            const std::string& line = wrapped.front();
            float textX = x + (w - GetTextWidth(line, scale)) / 2.0f;
            float baseline = GetCenteredTextBaseline(y + h / 2.0f, scale);
            DrawText(line, textX, baseline, scale, textColor);
        }
        return clicked;
    }

    void ProcessChar(unsigned int codepoint, int source) {
        // Any Unicode scalar is kept, stored as UTF-8; one the font lacks is
        // kept too, and shown as nothing (LoadFont).
        bool isScalar = codepoint < 0x110000 && !(codepoint >= 0xD800 && codepoint < 0xE000);
        if (s_activeInput && isScalar && IsFromSource(source, s_activeInputSource)) {
            if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                int start = std::min(s_selectionStart, s_cursorPos);
                int end = std::max(s_selectionStart, s_cursorPos);
                s_activeInput->erase(start, end - start);
                s_cursorPos = start;
                s_selectionStart = s_cursorPos;
            }
            if (ActiveInputRoom() == 0) {
                return;
            }
            std::string encoded;
            AppendUtf8(encoded, codepoint);
            s_activeInput->insert(s_cursorPos, encoded);
            s_cursorPos += static_cast<int>(encoded.length());
            s_selectionStart = s_cursorPos;
        }
    }

    void ProcessKey(int key, int action, int source) {
        if (key >= kFirstModifierKey && key < kFirstModifierKey + kModifierKeyCount)
        {
            // 1 is a press and 2 a repeat; 0, the release, lets go.
            s_modifierDown[key - kFirstModifierKey] = (action != 0);
        }
        if ((action == 1 || action == 2) && key == 67 /* C */ && IsCommandKeyDown()) {
            if (!s_activeSelectableId.empty() && !s_activeSelectableLines.empty() && !s_activeInput) {
                if (s_selStartLine != -1 && (s_selStartLine != s_selEndLine || s_selStartChar != s_selEndChar)) {
                    int lineA, charA, lineB, charB;
                    if (s_selStartLine < s_selEndLine || (s_selStartLine == s_selEndLine && s_selStartChar < s_selEndChar)) {
                        lineA = s_selStartLine; charA = s_selStartChar;
                        lineB = s_selEndLine; charB = s_selEndChar;
                    } else {
                        lineA = s_selEndLine; charA = s_selEndChar;
                        lineB = s_selStartLine; charB = s_selStartChar;
                    }

                    std::string copiedText;
                    for (int i = lineA; i <= lineB; ++i) {
                        if (i >= s_activeSelectableLines.size()) break;
                        int cStart = (i == lineA) ? charA : 0;
                        int cEnd = (i == lineB) ? charB : s_activeSelectableLines[i].length();
                        copiedText += s_activeSelectableLines[i].substr(cStart, cEnd - cStart);
                        if (i < lineB) copiedText += "\n";
                    }
                    glfwSetClipboardString(s_window, copiedText.c_str());
                }
            }
        }

        if (s_activeInput && IsFromSource(source, s_activeInputSource) &&
            (action == 1 /* PRESS */ || action == 2 /* REPEAT */)) {
            if (key == 259 /* GLFW_KEY_BACKSPACE */ && !s_activeInput->empty()) {
                if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                    int start = std::min(s_selectionStart, s_cursorPos);
                    int end = std::max(s_selectionStart, s_cursorPos);
                    s_activeInput->erase(start, end - start);
                    s_cursorPos = start;
                    s_selectionStart = s_cursorPos;
                } else if (s_cursorPos > 0) {
                    int targetPos = PreviousCharacterStart(*s_activeInput, s_cursorPos);
                    if (IsCommandKeyDown()) {
                        targetPos = s_cursorPos;
                        while (targetPos > 0 && (*s_activeInput)[targetPos - 1] != '\n') targetPos--;
                    } else if (IsAltDown()) {
                        auto IsWordChar = [](char c) {
                            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                        };
                        targetPos = s_cursorPos;
                        while (targetPos > 0 && !IsWordChar((*s_activeInput)[targetPos - 1]) && (*s_activeInput)[targetPos - 1] != '\n') targetPos--;
                        while (targetPos > 0 && IsWordChar((*s_activeInput)[targetPos - 1])) targetPos--;
                    }
                    s_activeInput->erase(targetPos, s_cursorPos - targetPos);
                    s_cursorPos = targetPos;
                    s_selectionStart = s_cursorPos;
                }
            }
            else if (key == 261 /* GLFW_KEY_DELETE */ && !s_activeInput->empty()) {
                if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                    int start = std::min(s_selectionStart, s_cursorPos);
                    int end = std::max(s_selectionStart, s_cursorPos);
                    s_activeInput->erase(start, end - start);
                    s_cursorPos = start;
                    s_selectionStart = s_cursorPos;
                } else if (s_cursorPos < s_activeInput->length()) {
                    int targetPos = NextCharacterEnd(*s_activeInput, s_cursorPos);
                    if (IsCommandKeyDown()) {
                        targetPos = s_cursorPos;
                        while (targetPos < s_activeInput->length() && (*s_activeInput)[targetPos] != '\n') targetPos++;
                    } else if (IsAltDown()) {
                        auto IsWordChar = [](char c) {
                            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                        };
                        targetPos = s_cursorPos;
                        while (targetPos < s_activeInput->length() && !IsWordChar((*s_activeInput)[targetPos]) && (*s_activeInput)[targetPos] != '\n') targetPos++;
                        while (targetPos < s_activeInput->length() && IsWordChar((*s_activeInput)[targetPos])) targetPos++;
                    }
                    s_activeInput->erase(s_cursorPos, targetPos - s_cursorPos);
                    s_selectionStart = s_cursorPos;
                }
            }
            else if (key == 257 /* GLFW_KEY_ENTER */ && action == 1) {
                s_enterPressed = true;
            }
            else if (key == 263 /* GLFW_KEY_LEFT */) {
                if (IsCommandKeyDown()) {
                    int start = s_cursorPos;
                    while (start > 0 && (*s_activeInput)[start - 1] != '\n') start--;
                    s_cursorPos = start;
                } else if (IsAltDown()) {
                    auto IsWordChar = [](char c) {
                        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                    };
                    while (s_cursorPos > 0 && !IsWordChar((*s_activeInput)[s_cursorPos - 1]) && (*s_activeInput)[s_cursorPos - 1] != '\n') s_cursorPos--;
                    while (s_cursorPos > 0 && IsWordChar((*s_activeInput)[s_cursorPos - 1])) s_cursorPos--;
                } else {
                    s_cursorPos = PreviousCharacterStart(*s_activeInput, s_cursorPos);
                }
                
                if (!IsShiftDown()) {
                    s_selectionStart = s_cursorPos;
                }
            }
            else if (key == 262 /* GLFW_KEY_RIGHT */) {
                if (IsCommandKeyDown()) {
                    int end = s_cursorPos;
                    while (end < s_activeInput->length() && (*s_activeInput)[end] != '\n') end++;
                    s_cursorPos = end;
                } else if (IsAltDown()) {
                    auto IsWordChar = [](char c) {
                        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                    };
                    while (s_cursorPos < s_activeInput->length() && !IsWordChar((*s_activeInput)[s_cursorPos]) && (*s_activeInput)[s_cursorPos] != '\n') s_cursorPos++;
                    while (s_cursorPos < s_activeInput->length() && IsWordChar((*s_activeInput)[s_cursorPos])) s_cursorPos++;
                } else {
                    s_cursorPos = NextCharacterEnd(*s_activeInput, s_cursorPos);
                }

                if (!IsShiftDown()) {
                    s_selectionStart = s_cursorPos;
                }
            }
            else if (key == 65 /* A */ && IsCommandKeyDown()) {
                s_selectionStart = 0;
                s_cursorPos = s_activeInput->length();
            }
            else if (key == 67 /* C */ && IsCommandKeyDown()) {
                if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                    int start = std::min(s_selectionStart, s_cursorPos);
                    int end = std::max(s_selectionStart, s_cursorPos);
                    glfwSetClipboardString(s_window, s_activeInput->substr(start, end - start).c_str());
                }
            }
            else if (key == 86 /* V */ && IsCommandKeyDown()) {
                const char* clip = glfwGetClipboardString(s_window);
                if (clip) {
                    if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                        int start = std::min(s_selectionStart, s_cursorPos);
                        int end = std::max(s_selectionStart, s_cursorPos);
                        s_activeInput->erase(start, end - start);
                        s_cursorPos = start;
                        s_selectionStart = s_cursorPos;
                    }
                    std::string s(clip);
                    // A paste longer than the field takes keeps what fits, cut
                    // between characters.
                    int room = ActiveInputRoom();
                    if (CharacterCount(s) > room) {
                        int characters = 0;
                        size_t byteIndex = 0;
                        for (; byteIndex < s.size(); ++byteIndex) {
                            if (!IsContinuationByte(s[byteIndex])) {
                                if (characters == room) {
                                    break;
                                }
                                characters++;
                            }
                        }
                        s.resize(byteIndex);
                    }
                    s_activeInput->insert(s_cursorPos, s);
                    s_cursorPos += s.length();
                    s_selectionStart = s_cursorPos;
                }
            }
            else if (key == 88 /* X */ && IsCommandKeyDown()) {
                if (s_selectionStart != -1 && s_selectionStart != s_cursorPos) {
                    int start = std::min(s_selectionStart, s_cursorPos);
                    int end = std::max(s_selectionStart, s_cursorPos);
                    glfwSetClipboardString(s_window, s_activeInput->substr(start, end - start).c_str());
                    s_activeInput->erase(start, end - start);
                    s_cursorPos = start;
                    s_selectionStart = s_cursorPos;
                }
            }
        }
    }

    void ProcessScroll(double xoffset, double yoffset, int source) {
        if (source < 0 || source == s_currentInputSource)
        {
            s_scrollDeltaY += yoffset;
            return;
        }
        s_inputSources[source == SecondInputSource ? 1 : 0].scrollDeltaY += yoffset;
    }

    bool IsAnyInputActive(int source)
    {
        return s_activeInput != nullptr && IsFromSource(source, s_activeInputSource);
    }

    bool IsInputActive(const std::string& buffer)
    {
        return s_activeInput == &buffer;
    }

    void LimitInputCharacters(const std::string& buffer, int maxCharacters)
    {
        s_limitedInput = &buffer;
        s_limitedInputCharacters = maxCharacters;
    }

    void FocusInput(std::string& buffer, int source)
    {
        s_activeInput = &buffer;
        s_activeInputSource = (source < 0) ? s_currentInputSource : source;
        s_cursorPos = static_cast<int>(buffer.length());
        s_selectionStart = s_cursorPos;
        s_isSelecting = false;
        s_enterPressed = false;
    }

    void ClearInputFocus()
    {
        s_activeInput = nullptr;
        s_cursorPos = -1;
        s_selectionStart = -1;
        s_isSelecting = false;
    }

    void BeginScrollView(float x, float y, float w, float h, float& scrollY, float contentHeight) {
        bool isHovered = (s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + h) &&
                         IsPointForCurrentLayer(s_mouseX, s_mouseY);
        if (isHovered && s_scrollDeltaY != 0.0) {
            scrollY += (float)s_scrollDeltaY * 35.0f; 
        }
        
        float maxScroll = (contentHeight > h) ? (contentHeight - h) : 0.0f;
        if (scrollY > 0.0f) scrollY = 0.0f;
        if (scrollY < -maxScroll) scrollY = -maxScroll;
        
        s_scrollRect = {x, y, w, h, true};
        
        glEnable(GL_SCISSOR_TEST);
        
        // Scale to physical pixels based on monitor/OS density (e.g. retina)
        float scaleX = (float)s_fbWidth / (float)s_width;
        float scaleY = (float)s_fbHeight / (float)s_height;
        
        // Expand scissor box by rendering margin to fully support anti-aliased borders 
        // that geometrically exceed their absolute container dimensions!
        float sfX = x - 2.0f;
        float sfY = y;
        float sfW = w + 4.0f;
        float sfH = h;
        
        glScissor((int)(sfX * scaleX), (int)((s_height - sfY - sfH) * scaleY), (int)(sfW * scaleX), (int)(sfH * scaleY));
    }
    
    void EndScrollView() {
        glDisable(GL_SCISSOR_TEST);
        s_scrollRect.active = false;
    }

    static float s_inputTextInsetLeft = 7.0f;

    void SetInputTextInsetLeft(float inset)
    {
        s_inputTextInsetLeft = inset;
    }

    float GetInputTextInsetLeft()
    {
        return s_inputTextInsetLeft;
    }

    void BeginRoundedClip(float x, float y, float w, float h, Corner corner)
    {
        s_roundedClip = {x, y, w, h, corner.radius, ShaderSmoothing(corner), true};
    }

    void EndRoundedClip()
    {
        s_roundedClip.active = false;
    }

    void BeginRotation(float centreX, float centreY, float radians)
    {
        s_rotation = glm::translate(glm::mat4(1.0f), glm::vec3(centreX, centreY, 0.0f)) *
                     glm::rotate(glm::mat4(1.0f), radians, glm::vec3(0.0f, 0.0f, 1.0f)) *
                     glm::translate(glm::mat4(1.0f), glm::vec3(-centreX, -centreY, 0.0f));
    }

    void EndRotation()
    {
        s_rotation = glm::mat4(1.0f);
    }

    bool DrawInput(float x, float y, float w, float h, std::string& buffer, glm::vec4 bgColor, glm::vec4 textColor, Corner corner, float borderWidth, glm::vec4 borderColor, const std::string& placeholder, float scale) {
        RecordWidgetRect(x, y, w, h);
        bool submitted = false;
        bool isHovered = (s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + h) &&
                         IsPointForCurrentLayer(s_mouseX, s_mouseY);
        if (s_scrollRect.active) {
            if (s_mouseX < s_scrollRect.x || s_mouseX > s_scrollRect.x + s_scrollRect.w ||
                s_mouseY < s_scrollRect.y || s_mouseY > s_scrollRect.y + s_scrollRect.h) {
                isHovered = false;
            }
        }
        if (isHovered) s_anyInputHovered = true;
        
        if (s_leftDown && !s_wasLeftDown) {
            if (isHovered) {
                static double s_lastClickTime = 0.0;
                static int s_clickCount = 0;
                double now = glfwGetTime();
                
                if (now - s_lastClickTime < 0.3) {
                    s_clickCount++;
                } else {
                    s_clickCount = 1;
                }
                s_lastClickTime = now;

                if (s_activeInput != &buffer) {
                    s_activeInput = &buffer;
                    s_activeInputSource = s_currentInputSource;
                    s_cursorPos = buffer.length();
                    s_selectionStart = s_cursorPos;
                    s_clickCount = 1;
                }
                float relX = s_mouseX - (x + s_inputTextInsetLeft);
                int clickPos = CalculateCursorPos(buffer, relX, scale);
                
                if (s_clickCount >= 3 && !buffer.empty()) {
                    int probe = clickPos;
                    if (probe >= buffer.length()) probe = buffer.length() - 1;
                    int start = probe;
                    int end = probe;
                    while (start > 0 && buffer[start - 1] != '\n') start--;
                    while (end < buffer.length() && buffer[end] != '\n') end++;
                    
                    s_selectionStart = start;
                    s_cursorPos = end;
                    s_isSelecting = false;
                } else if (s_clickCount == 2 && !buffer.empty()) {
                    auto IsWordChar = [](char c) {
                        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                    };
                    int probe = clickPos;
                    if (probe >= buffer.length()) probe = buffer.length() - 1;
                    
                    bool isWord = IsWordChar(buffer[probe]);
                    int start = probe;
                    int end = probe;
                    while (start > 0 && IsWordChar(buffer[start - 1]) == isWord && buffer[start - 1] != '\n') start--;
                    while (end < buffer.length() && IsWordChar(buffer[end]) == isWord && buffer[end] != '\n') end++;
                    
                    s_selectionStart = start;
                    s_cursorPos = end;
                    s_isSelecting = false;
                } else {
                    s_cursorPos = clickPos;
                    if (IsShiftDown()) {
                        if (s_selectionStart == -1) s_selectionStart = s_cursorPos;
                    } else {
                        s_selectionStart = s_cursorPos;
                    }
                    s_isSelecting = true;
                }
            } else if (s_activeInput == &buffer) {
                s_activeInput = nullptr;
                s_cursorPos = -1;
                s_selectionStart = -1;
                s_isSelecting = false;
            }
        } else if (s_leftDown && s_activeInput == &buffer && s_isSelecting) {
            float relX = s_mouseX - (x + s_inputTextInsetLeft);
            s_cursorPos = CalculateCursorPos(buffer, relX, scale);
        } else if (!s_leftDown && s_activeInput == &buffer) {
            s_isSelecting = false;
        }
        
        if (s_activeInput == &buffer && s_enterPressed) {
            submitted = true;
            s_enterPressed = false; // consume
            s_activeInput = nullptr; // Drop focus on submit
        }
        
        glm::vec4 currentBg = bgColor;
        glm::vec4 currentBorder = borderColor;
        
        if (s_activeInput == &buffer) {
            currentBorder = glm::vec4(std::min(borderColor.r * 1.5f, 1.0f), std::min(borderColor.g * 1.5f, 1.0f), std::min(borderColor.b * 1.5f, 1.0f), borderColor.a);
            s_cursorPos = std::max(0, std::min((int)buffer.length(), s_cursorPos));
            s_selectionStart = std::max(0, std::min((int)buffer.length(), s_selectionStart));
        }
        
        DrawPanel(x, y, w, h, currentBg, corner, borderWidth, currentBorder);
        
        
        // On the cap-height line, as DrawButtonWithText places its text.
        float textY = GetCenteredTextBaseline(y + h / 2.0f, scale);

        // Draw selection highlight
        if (s_activeInput == &buffer && s_selectionStart != s_cursorPos) {
            int start = std::min(s_selectionStart, s_cursorPos);
            int end = std::max(s_selectionStart, s_cursorPos);
            float startX = x + s_inputTextInsetLeft + GetTextWidth(buffer.substr(0, start), scale);
            float selW = GetTextWidth(buffer.substr(start, end - start), scale);
            if (startX < x + w - InputTextInsetRight) {
                float maxW = (x + w - InputTextInsetRight) - startX;
                DrawPanel(startX, y + 4.0f, std::min(selW, maxW), h - 8.0f, s_textSelectionColor);
            }
        }

        // Draw placeholder unconditionally on background if buffer is empty
        if (buffer.empty() && !placeholder.empty()) {
            std::vector<std::string> wrappedPh = WrapText(placeholder, w - (s_inputTextInsetLeft + InputTextInsetRight), scale, TextWrapMode::Ellipsis);
            if (!wrappedPh.empty()) {
                DrawText(wrappedPh.front(), x + s_inputTextInsetLeft, textY, scale, glm::vec4(0.616f, 0.604f, 0.573f, 1.0f)); // #9d9a92 exact coloring
            }
        }
        
        std::string displayStr = buffer;
        
        if (!displayStr.empty()) {
            std::vector<std::string> wrapped = WrapText(displayStr, w - (s_inputTextInsetLeft + InputTextInsetRight), scale, TextWrapMode::Ellipsis);
            if (!wrapped.empty()) {
                DrawText(wrapped.front(), x + s_inputTextInsetLeft, textY, scale, textColor);
            }
        }

        // Draw cursor line
        if (s_activeInput == &buffer && s_selectionStart == s_cursorPos) {
            if (std::fmod(glfwGetTime(), 1.0) < 0.5) {
                float curX = x + s_inputTextInsetLeft + GetTextWidth(buffer.substr(0, s_cursorPos), scale);
                if (curX <= x + w - InputTextInsetRight) {
                    DrawText("_", curX, textY, scale, textColor); 
                }
            }
        }
        
        return submitted;
    }

    namespace
    {
        // A wrapped field's lines and where each starts in its buffer. A
        // line is the buffer's own text from there (WrapText drops at most
        // the one space a line was broken at), so it is found from the end
        // of the line before.
        struct WrappedLines
        {
            std::vector<std::string> lines;
            std::vector<int> starts;
        };

        WrappedLines WrapField(const std::string& buffer, float textWidth, float scale)
        {
            WrappedLines wrapped;
            wrapped.lines = WrapText(buffer, textWidth, scale, TextWrapMode::Wrap);
            if (wrapped.lines.empty())
            {
                wrapped.lines.push_back(std::string());
            }
            size_t searchFrom = 0;
            for (const std::string& line : wrapped.lines)
            {
                size_t found = line.empty() ? std::string::npos : buffer.find(line, searchFrom);
                size_t start = found == std::string::npos ? searchFrom : found;
                start = std::min(start, buffer.length());
                wrapped.starts.push_back(static_cast<int>(start));
                searchFrom = std::min(buffer.length(), start + line.length());
            }
            return wrapped;
        }

        // The line a byte index is on: the last whose start is at or before
        // it.
        size_t LineOfIndex(const WrappedLines& wrapped, int index)
        {
            size_t line = 0;
            for (size_t candidate = 0; candidate < wrapped.starts.size(); ++candidate)
            {
                if (wrapped.starts[candidate] <= index)
                {
                    line = candidate;
                }
            }
            return line;
        }

        // Where a line ends in the buffer: where the next begins, less the
        // space or newline it was broken at.
        int LineEnd(const WrappedLines& wrapped, size_t line, const std::string& buffer)
        {
            if (line + 1 >= wrapped.starts.size())
            {
                return static_cast<int>(buffer.length());
            }
            int end = wrapped.starts[line + 1];
            if (end > wrapped.starts[line] &&
                (buffer[static_cast<size_t>(end - 1)] == ' ' || buffer[static_cast<size_t>(end - 1)] == '\n'))
            {
                --end;
            }
            return end;
        }
    }

    float MeasureInputWrapped(const std::string& buffer, float w, float lineHeight, float scale)
    {
        float textWidth = w - (s_inputTextInsetLeft + InputTextInsetRight);
        return static_cast<float>(WrapField(buffer, textWidth, scale).lines.size()) * lineHeight;
    }

    bool DrawInputWrapped(float x, float y, float w, float h, std::string& buffer, glm::vec4 bgColor, glm::vec4 textColor,
                          float lineHeight, Corner corner, float borderWidth, glm::vec4 borderColor,
                          const std::string& placeholder, float scale)
    {
        RecordWidgetRect(x, y, w, h);
        bool isSubmitted = false;
        bool isHovered = (s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + h) &&
                         IsPointForCurrentLayer(s_mouseX, s_mouseY);
        if (s_scrollRect.active)
        {
            if (s_mouseX < s_scrollRect.x || s_mouseX > s_scrollRect.x + s_scrollRect.w || s_mouseY < s_scrollRect.y ||
                s_mouseY > s_scrollRect.y + s_scrollRect.h)
            {
                isHovered = false;
            }
        }
        if (isHovered)
        {
            s_anyInputHovered = true;
        }

        float textX = x + s_inputTextInsetLeft;
        float textWidth = w - (s_inputTextInsetLeft + InputTextInsetRight);
        WrappedLines wrapped = WrapField(buffer, textWidth, scale);
        float blockHeight = static_cast<float>(wrapped.lines.size()) * lineHeight;
        float blockTop = y + (h - blockHeight) / 2.0f;

        // The byte index a point in the field stands for: its line by its
        // height, its place on the line by its width.
        auto IndexAt = [&](float pointX, float pointY) -> int
        {
            float row = (pointY - blockTop) / lineHeight;
            size_t line = row <= 0.0f ? 0 : std::min(wrapped.lines.size() - 1, static_cast<size_t>(row));
            int start = wrapped.starts[line];
            int end = LineEnd(wrapped, line, buffer);
            std::string text = buffer.substr(static_cast<size_t>(start), static_cast<size_t>(end - start));
            return start + CalculateCursorPos(text, pointX - textX, scale);
        };

        if (s_leftDown && !s_wasLeftDown)
        {
            if (isHovered)
            {
                if (s_activeInput != &buffer)
                {
                    s_activeInput = &buffer;
                    s_activeInputSource = s_currentInputSource;
                }
                s_cursorPos = IndexAt(s_mouseX, s_mouseY);
                if (IsShiftDown())
                {
                    if (s_selectionStart == -1)
                    {
                        s_selectionStart = s_cursorPos;
                    }
                }
                else
                {
                    s_selectionStart = s_cursorPos;
                }
                s_isSelecting = true;
            }
            else if (s_activeInput == &buffer)
            {
                s_activeInput = nullptr;
                s_cursorPos = -1;
                s_selectionStart = -1;
                s_isSelecting = false;
            }
        }
        else if (s_leftDown && s_activeInput == &buffer && s_isSelecting)
        {
            s_cursorPos = IndexAt(s_mouseX, s_mouseY);
        }
        else if (!s_leftDown && s_activeInput == &buffer)
        {
            s_isSelecting = false;
        }

        if (s_activeInput == &buffer && s_enterPressed)
        {
            isSubmitted = true;
            s_enterPressed = false;
            s_activeInput = nullptr;
        }

        glm::vec4 currentBorder = borderColor;
        bool isActive = s_activeInput == &buffer;
        if (isActive)
        {
            currentBorder = glm::vec4(std::min(borderColor.r * 1.5f, 1.0f), std::min(borderColor.g * 1.5f, 1.0f),
                                      std::min(borderColor.b * 1.5f, 1.0f), borderColor.a);
            s_cursorPos = std::max(0, std::min(static_cast<int>(buffer.length()), s_cursorPos));
            s_selectionStart = std::max(0, std::min(static_cast<int>(buffer.length()), s_selectionStart));
        }
        DrawPanel(x, y, w, h, bgColor, corner, borderWidth, currentBorder);

        // The selection, a band on each line it covers.
        if (isActive && s_selectionStart != s_cursorPos)
        {
            int selectionFrom = std::min(s_selectionStart, s_cursorPos);
            int selectionTo = std::max(s_selectionStart, s_cursorPos);
            for (size_t line = 0; line < wrapped.lines.size(); ++line)
            {
                int start = wrapped.starts[line];
                int end = LineEnd(wrapped, line, buffer);
                int from = std::max(start, selectionFrom);
                int to = std::min(end, selectionTo);
                if (from >= to)
                {
                    continue;
                }
                float bandX = textX + GetTextWidth(buffer.substr(static_cast<size_t>(start), static_cast<size_t>(from - start)), scale);
                float bandWidth = GetTextWidth(buffer.substr(static_cast<size_t>(from), static_cast<size_t>(to - from)), scale);
                float lineTop = blockTop + lineHeight * static_cast<float>(line);
                DrawPanel(bandX, lineTop + 1.0f, std::min(bandWidth, x + w - InputTextInsetRight - bandX), lineHeight - 2.0f,
                          s_textSelectionColor);
            }
        }

        if (buffer.empty() && !placeholder.empty())
        {
            std::vector<std::string> shown = WrapText(placeholder, textWidth, scale, TextWrapMode::Ellipsis);
            if (!shown.empty())
            {
                DrawText(shown.front(), textX, GetCenteredTextBaseline(blockTop + lineHeight / 2.0f, scale), scale,
                         glm::vec4(0.616f, 0.604f, 0.573f, 1.0f));
            }
        }
        for (size_t line = 0; line < wrapped.lines.size(); ++line)
        {
            float baseline = GetCenteredTextBaseline(blockTop + lineHeight * (static_cast<float>(line) + 0.5f), scale);
            DrawText(wrapped.lines[line], textX, baseline, scale, textColor);
        }

        // The cursor, on the line its index is on.
        if (isActive && s_selectionStart == s_cursorPos && std::fmod(glfwGetTime(), 1.0) < 0.5)
        {
            size_t line = LineOfIndex(wrapped, s_cursorPos);
            int start = wrapped.starts[line];
            float cursorX = textX + GetTextWidth(buffer.substr(static_cast<size_t>(start), static_cast<size_t>(s_cursorPos - start)), scale);
            float baseline = GetCenteredTextBaseline(blockTop + lineHeight * (static_cast<float>(line) + 0.5f), scale);
            DrawText("_", std::min(cursorX, x + w - InputTextInsetRight), baseline, scale, textColor);
        }
        return isSubmitted;
    }

    size_t DecodeUtf8(const std::string& text, size_t index, unsigned int& codepoint)
    {
        constexpr unsigned int kReplacementCharacter = 0xFFFD;
        unsigned char lead = static_cast<unsigned char>(text[index]);
        size_t length = 0;
        unsigned int minimum = 0;
        if (lead < 0x80)
        {
            codepoint = lead;
            return 1;
        }
        else if ((lead & 0xE0) == 0xC0)
        {
            length = 2;
            minimum = 0x80;
            codepoint = lead & 0x1F;
        }
        else if ((lead & 0xF0) == 0xE0)
        {
            length = 3;
            minimum = 0x800;
            codepoint = lead & 0x0F;
        }
        else if ((lead & 0xF8) == 0xF0)
        {
            length = 4;
            minimum = 0x10000;
            codepoint = lead & 0x07;
        }
        else
        {
            codepoint = kReplacementCharacter;
            return 1;
        }

        if (index + length > text.length())
        {
            codepoint = kReplacementCharacter;
            return 1;
        }
        for (size_t offset = 1; offset < length; ++offset)
        {
            unsigned char byte = static_cast<unsigned char>(text[index + offset]);
            if ((byte & 0xC0) != 0x80)
            {
                codepoint = kReplacementCharacter;
                return 1;
            }
            codepoint = (codepoint << 6) | (byte & 0x3F);
        }
        // An overlong form, a surrogate or past U+10FFFF is not a character.
        bool isSurrogate = codepoint >= 0xD800 && codepoint < 0xE000;
        if (codepoint < minimum || isSurrogate || codepoint > 0x10FFFF)
        {
            codepoint = kReplacementCharacter;
            return 1;
        }
        return length;
    }

    bool LoadFont(const std::string& fontPath, float fontSize) {
        return BakeFont(fontPath, fontSize, s_fonts[0]);
    }

    int AddFont(const std::string& fontPath, float fontSize)
    {
        for (size_t index = 1; index < s_fonts.size(); index++)
        {
            if (s_fonts[index].path == fontPath && s_fonts[index].size == fontSize)
            {
                return static_cast<int>(index);
            }
        }
        FontFace face;
        face.path = fontPath;
        face.size = fontSize;
        if (!BakeFont(fontPath, fontSize, face))
        {
            return -1;
        }
        s_fonts.push_back(face);
        return static_cast<int>(s_fonts.size()) - 1;
    }

    void UseFont(int font)
    {
        s_currentFont = (font > 0 && font < static_cast<int>(s_fonts.size())) ? font : 0;
    }

    int CurrentFontIndex()
    {
        return s_currentFont;
    }

    namespace
    {
    void BakeAtlas(const unsigned char* font, float fontSize, int side, stbtt_bakedchar* glyphs, GLuint& texture,
                   const std::string& fontPath)
    {
        std::vector<unsigned char> bitmap(static_cast<size_t>(side) * static_cast<size_t>(side));
        int bakedRows = stbtt_BakeFontBitmap(font, 0, fontSize, bitmap.data(), side, side, kFirstGlyph,
                                             kGlyphEnd - kFirstGlyph, glyphs);
        if (bakedRows <= 0)
        {
            // Negative is how many glyphs fitted before the atlas filled.
            std::cerr << "BendGUI baked only " << -bakedRows << " of " << (kGlyphEnd - kFirstGlyph) << " glyphs of "
                      << fontPath << " at " << fontSize << " px\n";
        }
        if (texture != 0)
        {
            glDeleteTextures(1, &texture);
        }
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RED, side, side, 0, GL_RED, GL_UNSIGNED_BYTE, bitmap.data());
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    }

    bool BakeFont(const std::string& fontPath, float fontSize, FontFace& face) {
        std::ifstream file(std::filesystem::path(fontPath), std::ios::binary | std::ios::ate);
        if (!file.is_open()) {
            std::cerr << "BendGUI failed to load font at: " << fontPath << "\n";
            return false;
        }
        std::streamsize size = file.tellg();
        file.seekg(0, std::ios::beg);
        std::vector<unsigned char> ttf_buffer(size);
        if(!file.read(reinterpret_cast<char*>(ttf_buffer.data()), size)) return false;

        face.path = fontPath;
        face.size = fontSize;
        BakeAtlas(ttf_buffer.data(), fontSize, kFullAtlasSide, face.glyphs, face.texture, fontPath);
        for (FontLevel& level : face.smaller)
        {
            glDeleteTextures(1, &level.texture);
        }
        face.smaller.clear();
        float levelSize = fontSize * 0.5f;
        int levelSide = kFullAtlasSide / 2;
        while (levelSize >= kSmallestLevelPixels && static_cast<int>(face.smaller.size()) < kMostFontLevels)
        {
            FontLevel level;
            level.size = levelSize;
            level.atlasSide = levelSide;
            BakeAtlas(ttf_buffer.data(), levelSize, levelSide, level.glyphs, level.texture, fontPath);
            face.smaller.push_back(level);
            levelSize *= 0.5f;
            levelSide /= 2;
        }
        return true;
    }
    }

    void DrawSelectableTextMultiline(const std::string& id, const std::vector<std::string>& lines, float x, float y, float w, float lineH, float scale, glm::vec4 color) {
        if (s_activeSelectableId == id) {
            s_activeSelectableLines = lines;

            static std::vector<std::string> s_cachedLines;
            static std::string s_cachedId = "";

            if (s_cachedId != id || s_cachedLines != lines) {
                if (s_selStartAbsIdx >= 0 && !lines.empty()) {
                    auto resolveIdx = [](int targetIdx, const std::vector<std::string>& lns, int& outLine, int& outChar) {
                        int curIdx = 0;
                        outLine = lns.size() - 1;
                        outChar = lns.back().length();
                        for (int i = 0; i < lns.size(); i++) {
                            int lineLen = lns[i].length();
                            if (targetIdx >= curIdx && targetIdx <= curIdx + lineLen) {
                                outLine = i;
                                outChar = targetIdx - curIdx;
                                break;
                            }
                            curIdx += lineLen;
                        }
                    };

                    resolveIdx(s_selStartAbsIdx, lines, s_selStartLine, s_selStartChar);
                    resolveIdx(s_selEndAbsIdx, lines, s_selEndLine, s_selEndChar);
                }
                s_cachedId = id;
                s_cachedLines = lines;
            }
        }

        bool isHoveredAnywhere = (s_mouseX >= x && s_mouseX <= x + w && s_mouseY >= y && s_mouseY <= y + lines.size() * lineH) &&
                                 IsPointForCurrentLayer(s_mouseX, s_mouseY);
        if (s_scrollRect.active) {
            if (s_mouseX < s_scrollRect.x || s_mouseX > s_scrollRect.x + s_scrollRect.w ||
                s_mouseY < s_scrollRect.y || s_mouseY > s_scrollRect.y + s_scrollRect.h) {
                isHoveredAnywhere = false;
            }
        }
        if (isHoveredAnywhere) {
            s_anyInputHovered = true; // Show text cursor
        }

        bool textSelectionChanged = false;

        if (s_leftDown && !s_wasLeftDown) {
            if (isHoveredAnywhere) {
                static double s_lastClickTime = 0.0;
                static int s_clickCount = 0;
                double now = glfwGetTime();
                
                if (now - s_lastClickTime < 0.3) {
                    s_clickCount++;
                } else {
                    s_clickCount = 1;
                }
                s_lastClickTime = now;

                if (s_activeInput) {
                    s_activeInput = nullptr;
                    s_cursorPos = -1;
                    s_selectionStart = -1;
                    s_isSelecting = false;
                }
                
                if (s_activeSelectableId != id) {
                    s_activeSelectableId = id;
                    s_activeSelectableLines = lines;
                    s_clickCount = 1;
                }
                
                float relY = s_mouseY - y;
                int clickLine = std::max(0, std::min((int)lines.size() - 1, (int)(relY / lineH)));
                float relX = s_mouseX - x;
                int clickChar = CalculateCursorPos(lines[clickLine], relX, scale);
                
                if (s_clickCount >= 3) {
                    s_selStartLine = 0;
                    s_selStartChar = 0;
                    s_selEndLine = lines.size() - 1;
                    s_selEndChar = lines.back().length();
                    s_selectableIsSelecting = false;
                    textSelectionChanged = true;
                } else if (s_clickCount == 2) {
                    auto IsWordChar = [](char c) {
                        return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || (static_cast<unsigned char>(c) & 0x80) != 0;
                    };
                    const std::string& lineStr = lines[clickLine];
                    int probe = clickChar;
                    if (probe >= lineStr.length()) probe = lineStr.length() - 1;
                    if (probe < 0) probe = 0;
                    
                    if (lineStr.empty()) {
                        s_selStartChar = 0;
                        s_selEndChar = 0;
                    } else {
                        bool isWord = IsWordChar(lineStr[probe]);
                        int start = probe;
                        int end = probe;
                        while (start > 0 && IsWordChar(lineStr[start - 1]) == isWord && lineStr[start - 1] != '\n') start--;
                        while (end < lineStr.length() && IsWordChar(lineStr[end]) == isWord && lineStr[end] != '\n') end++;
                        s_selStartChar = start;
                        s_selEndChar = end;
                    }
                    s_selStartLine = clickLine;
                    s_selEndLine = clickLine;
                    s_selectableIsSelecting = false;
                    textSelectionChanged = true;
                } else {
                    s_selStartLine = clickLine;
                    s_selStartChar = clickChar;
                    s_selEndLine = clickLine;
                    s_selEndChar = clickChar;
                    s_selectableIsSelecting = true;
                    textSelectionChanged = true;
                }
            } else if (s_activeSelectableId == id) {
                s_activeSelectableId = "";
                s_selectableIsSelecting = false;
                s_selStartAbsIdx = -1;
            }
        } else if (s_leftDown && s_activeSelectableId == id && s_selectableIsSelecting) {
            float relY = s_mouseY - y;
            s_selEndLine = std::max(0, std::min((int)lines.size() - 1, (int)(relY / lineH)));
            float relX = s_mouseX - x;
            s_selEndChar = CalculateCursorPos(lines[s_selEndLine], relX, scale);
            textSelectionChanged = true;
        } else if (!s_leftDown && s_activeSelectableId == id) {
            s_selectableIsSelecting = false;
        }

        if (textSelectionChanged && s_activeSelectableId == id && !lines.empty()) {
            int stIdx = 0;
            for (int i = 0; i < s_selStartLine && i < lines.size(); i++) stIdx += lines[i].length();
            if (s_selStartLine < lines.size()) stIdx += std::min((int)lines[s_selStartLine].length(), s_selStartChar);
            s_selStartAbsIdx = stIdx;
            
            int enIdx = 0;
            for (int i = 0; i < s_selEndLine && i < lines.size(); i++) enIdx += lines[i].length();
            if (s_selEndLine < lines.size()) enIdx += std::min((int)lines[s_selEndLine].length(), s_selEndChar);
            s_selEndAbsIdx = enIdx;
        }

        // Draw selection
        if (s_activeSelectableId == id && s_selStartLine != -1 && (s_selStartLine != s_selEndLine || s_selStartChar != s_selEndChar)) {
            int lineA, charA, lineB, charB;
            if (s_selStartLine < s_selEndLine || (s_selStartLine == s_selEndLine && s_selStartChar < s_selEndChar)) {
                lineA = s_selStartLine; charA = s_selStartChar;
                lineB = s_selEndLine; charB = s_selEndChar;
            } else {
                lineA = s_selEndLine; charA = s_selEndChar;
                lineB = s_selStartLine; charB = s_selStartChar;
            }

            for (int i = 0; i < lines.size(); ++i) {
                if (i >= lineA && i <= lineB) {
                    int cStart = (i == lineA) ? charA : 0;
                    int cEnd = (i == lineB) ? charB : lines[i].length();
                    if (cStart != cEnd) {
                        float startX = x + GetTextWidth(lines[i].substr(0, cStart), scale);
                        float selW = GetTextWidth(lines[i].substr(cStart, cEnd - cStart), scale);
                        DrawPanel(startX, y + i * lineH, selW, lineH, s_textSelectionColor);
                    }
                }
            }
        }

        for (int i = 0; i < lines.size(); ++i) {
            DrawText(lines[i], x, y + i * lineH + 15.0f, scale, color);
        }
    }

    void DrawText(const std::string& text, float x, float y, float scale, glm::vec4 color) {
        if (!CurrentFont().texture || text.empty()) return;

        if (s_scrollRect.active) {
            // Roughly approximate max text line height padding (50px overflow bounds) before CPU cull
            if (y > s_scrollRect.y + s_scrollRect.h + 50.0f || y < s_scrollRect.y - 50.0f) return;
        }

        ++s_frameStats.texts;
        s_frameStats.textCharacters += static_cast<long long>(text.length());
        glUseProgram(textShader);
        glm::mat4 projection = Projection();
        glUniformMatrix4fv(loc_proj_txt, 1, GL_FALSE, glm::value_ptr(projection));
        glUniform4fv(loc_color_txt, 1, glm::value_ptr(color));
        applyClipUniforms(s_textClipUniforms);
        
        float x_offset = 0.0f;
        float y_offset = 0.0f;
        float baseScale = scale * 0.5f; // Hardcoded Retina 2X logical oversampling factor

        // Drawn from the smallest bake still at least as large as the text
        // comes out in the framebuffer's pixels; the full bake past them.
        const FontFace& face = CurrentFont();
        float pixelScale = (s_width > 0) ? (float)s_fbWidth / (float)s_width : 1.0f;
        float drawnPixels = face.size * baseScale * pixelScale;
        const FontLevel* level = nullptr;
        for (const FontLevel& smaller : face.smaller)
        {
            if (smaller.size >= drawnPixels)
            {
                level = &smaller;
            }
        }

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, (level != nullptr) ? level->texture : face.texture);
        glBindVertexArray(fontVAO);

        static std::vector<float> vertices;
        vertices.clear();

        size_t index = 0;
        while (index < text.length()) {
            unsigned int codepoint = 0;
            index += DecodeUtf8(text, index, codepoint);
            const stbtt_bakedchar* fullGlyph = FindGlyph(codepoint);
            if (fullGlyph != nullptr && level != nullptr)
            {
                // Placed by the full bake's advance, as it is measured; its
                // box and its texels the smaller bake's, grown to match.
                const stbtt_bakedchar& glyph = level->glyphs[codepoint - kFirstGlyph];
                float grown = face.size / level->size * baseScale;
                float side = static_cast<float>(level->atlasSide);
                float vx0 = x + x_offset * baseScale + glyph.xoff * grown;
                float vy0 = y + glyph.yoff * grown;
                float vx1 = vx0 + (glyph.x1 - glyph.x0) * grown;
                float vy1 = vy0 + (glyph.y1 - glyph.y0) * grown;
                float s0 = glyph.x0 / side;
                float t0 = glyph.y0 / side;
                float s1 = glyph.x1 / side;
                float t1 = glyph.y1 / side;
                vertices.insert(vertices.end(), {
                    vx0, vy0, s0, t0,
                    vx0, vy1, s0, t1,
                    vx1, vy1, s1, t1,

                    vx0, vy0, s0, t0,
                    vx1, vy1, s1, t1,
                    vx1, vy0, s1, t0
                });
                x_offset += fullGlyph->xadvance;
            }
            else if (fullGlyph != nullptr) {
                stbtt_aligned_quad q;
                stbtt_GetBakedQuad(CurrentFont().glyphs, 2048, 2048, static_cast<int>(codepoint - kFirstGlyph), &x_offset, &y_offset, &q, 1);
                
                float vx0 = x + q.x0 * baseScale;
                float vy0 = y + q.y0 * baseScale;
                float vx1 = x + q.x1 * baseScale;
                float vy1 = y + q.y1 * baseScale;
                
                vertices.insert(vertices.end(), {
                    vx0, vy0, q.s0, q.t0,
                    vx0, vy1, q.s0, q.t1,
                    vx1, vy1, q.s1, q.t1,
                    
                    vx0, vy0, q.s0, q.t0,
                    vx1, vy1, q.s1, q.t1,
                    vx1, vy0, q.s1, q.t0
                });
            }
        }
        
        if (!vertices.empty()) {
            glBindBuffer(GL_ARRAY_BUFFER, fontVBO);
            // Buffer orphaning for dynamic streaming: extremely fast on modern drivers
            glBufferData(GL_ARRAY_BUFFER, vertices.size() * sizeof(float), vertices.data(), GL_DYNAMIC_DRAW); 
            glDrawArrays(GL_TRIANGLES, 0, vertices.size() / 4);
        }

        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    float GetTextWidth(const std::string& text, float scale) {
        s_frameStats.charactersMeasured += static_cast<long long>(text.length());
        float w = 0.0f;
        float baseScale = scale * 0.5f; // Match layout scale factor
        size_t index = 0;
        while (index < text.length())
        {
            unsigned int codepoint = 0;
            index += DecodeUtf8(text, index, codepoint);
            w += GlyphAdvance(codepoint) * baseScale;
        }
        return w;
    }

    float GetCenteredTextBaseline(float centerY, float scale) {
        // 'H' is the reference: flat topped and sitting exactly on the baseline,
        // so its bitmap height is the cap height with no curve overshoot in it.
        const stbtt_bakedchar& capitalGlyph = CurrentFont().glyphs['H' - kFirstGlyph];
        if (capitalGlyph.y1 <= capitalGlyph.y0) return centerY;

        float baseScale = scale * 0.5f; // Match layout scale factor
        float capHeight = (float)(capitalGlyph.y1 - capitalGlyph.y0) * baseScale;

        // The cap box runs from one cap height above the baseline down to it, so
        // putting its middle on centerY drops the baseline half a cap below.
        return centerY + capHeight * 0.5f;
    }

    namespace
    {
        // `width` with the characters of text[start, end) added to it, one
        // after another: what GetTextWidth gives for whatever `width` was
        // measured from followed by those characters, to the last bit, as
        // it adds the same terms in the same order.
        float WidthAfter(float width, const std::string& text, size_t start, size_t end, float baseScale)
        {
            s_frameStats.charactersMeasured += static_cast<long long>(end > start ? end - start : 0);
            size_t index = start;
            while (index < end)
            {
                unsigned int codepoint = 0;
                index += DecodeUtf8(text, index, codepoint);
                width += GlyphAdvance(codepoint) * baseScale;
            }
            return width;
        }

        float WidthAfter(float width, const std::string& text, float baseScale)
        {
            return WidthAfter(width, text, 0, text.length(), baseScale);
        }
    }

    // The widths are kept as the line and the word grow rather than measured
    // again from their start at every word and every letter, and a character
    // is appended where it lies rather than copied out first: the lines come
    // out exactly as when each was measured whole (WidthAfter), in a fraction
    // of the time.
    std::vector<std::string> WrapText(const std::string& text, float maxWidth, float scale, TextWrapMode mode) {
        ++s_frameStats.wrapTexts;
        if (mode == TextWrapMode::None) return {text};

        float baseScale = scale * 0.5f; // GetTextWidth's
        std::vector<std::string> lines;
        std::string currentLine;
        // GetTextWidth(currentLine), and GetTextWidth(currentWord).
        float lineWidth = 0.0f;
        float wordWidth = 0.0f;

        float ellipsisWidth = (mode == TextWrapMode::Ellipsis) ? GetTextWidth("...", scale) : 0.0f;
        float effectiveMaxWidth = (mode == TextWrapMode::Ellipsis) ? (maxWidth - ellipsisWidth) : maxWidth;

        std::string currentWord;
        // A line begun again: its width measured from its start.
        auto startLine = [&](const std::string& line) {
            currentLine = line;
            lineWidth = WidthAfter(0.0f, currentLine, baseScale);
        };
        for (size_t i = 0; i < text.length(); ++i) {
            char c = text[i];
            // The whole character, so a word broken in two is never broken
            // inside one; a space and a newline are one byte each.
            size_t characterStart = i;
            size_t characterEnd = static_cast<size_t>(NextCharacterEnd(text, static_cast<int>(i)));
            i = characterEnd - 1;

            if (c == '\n') {
                if (!currentWord.empty()) {
                    float joinedWidth = WidthAfter(lineWidth, currentWord, baseScale);
                    if (joinedWidth > effectiveMaxWidth && !currentLine.empty()) {
                        lines.push_back(currentLine);
                        if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                        startLine(currentWord);
                    } else {
                        currentLine += currentWord;
                        lineWidth = joinedWidth;
                    }
                    currentWord.clear();
                    wordWidth = 0.0f;
                }
                lines.push_back(currentLine);
                if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                currentLine.clear();
                lineWidth = 0.0f;
                continue;
            }

            if (std::isspace(static_cast<unsigned char>(c))) {
                currentWord += c;
                float joinedWidth = WidthAfter(lineWidth, currentWord, baseScale);
                if (joinedWidth > effectiveMaxWidth && !currentLine.empty()) {
                    lines.push_back(currentLine);
                    if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                    std::string next = currentWord;
                    if (!next.empty() && std::isspace(static_cast<unsigned char>(next.front()))) {
                        next.erase(0, 1);
                    }
                    startLine(next);
                } else {
                    currentLine += currentWord;
                    lineWidth = joinedWidth;
                }
                currentWord.clear();
                wordWidth = 0.0f;
            } else {
                currentWord.append(text, characterStart, characterEnd - characterStart);
                wordWidth = WidthAfter(wordWidth, text, characterStart, characterEnd, baseScale);
                if (wordWidth > effectiveMaxWidth) {
                    if (!currentLine.empty()) {
                        lines.push_back(currentLine);
                        if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                        currentLine.clear();
                        lineWidth = 0.0f;
                    }
                    currentWord.erase(currentWord.length() - (characterEnd - characterStart));
                    lines.push_back(currentWord);
                    if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                    startLine(text.substr(characterStart, characterEnd - characterStart));
                    currentWord.clear();
                    wordWidth = 0.0f;
                }
            }
        }

        if (!currentWord.empty()) {
            float joinedWidth = WidthAfter(lineWidth, currentWord, baseScale);
            if (joinedWidth > effectiveMaxWidth && !currentLine.empty()) {
                lines.push_back(currentLine);
                if (mode == TextWrapMode::Ellipsis) return {lines.front() + "..."};
                currentLine = currentWord;
            } else {
                currentLine += currentWord;
            }
        }

        if (!currentLine.empty()) {
            lines.push_back(currentLine);
        }

        if (lines.empty()) lines.push_back("");

        s_frameStats.wrappedLines += static_cast<long long>(lines.size());
        return lines;
    }

    unsigned int LoadIcon(const std::string& path) {
        int width, height, nrChannels;
        unsigned char *data = stbi_load(path.c_str(), &width, &height, &nrChannels, 4); // Force 4 channels
        if (!data) {
            std::cerr << "BendGUI failed to load icon: " << path << "\n";
            return 0;
        }

        GLuint texture;
        glGenTextures(1, &texture);
        glBindTexture(GL_TEXTURE_2D, texture);

        // Use GL_LINEAR to avoid NPOT mipmap incompleteness issues
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);

        glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

        stbi_image_free(data);
        return texture;
    }

    void DrawIcon(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint) {
        float scaleX = (s_width > 0) ? (float)s_fbWidth / (float)s_width : 1.0f;
        float scaleY = (s_height > 0) ? (float)s_fbHeight / (float)s_height : 1.0f;
        
        x = std::round(x * scaleX) / scaleX;
        y = std::round(y * scaleY) / scaleY;
        w = std::round(w * scaleX) / scaleX;
        h = std::round(h * scaleY) / scaleY;

        DrawIconUnsnapped(texture, x, y, w, h, tint);
    }

    // An icon as a template in the tint, or a picture in its own colours.
    static void DrawTexturedQuad(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint, bool inColour)
    {
        if (!texture)
        {
            return;
        }

        if (s_scrollRect.active) {
            if (y > s_scrollRect.y + s_scrollRect.h || y + h < s_scrollRect.y) return;
        }

        ++s_frameStats.icons;
        glUseProgram(iconShader);
        
        glm::mat4 projection = Projection();
        
        glm::mat4 model = glm::mat4(1.0f);
        model = glm::translate(model, glm::vec3(x, y, 0.0f));
        model = glm::scale(model, glm::vec3(w, h, 1.0f));
        
        glUniformMatrix4fv(loc_proj_icon, 1, GL_FALSE, glm::value_ptr(projection));
        glUniformMatrix4fv(loc_model_icon, 1, GL_FALSE, glm::value_ptr(model));
        glUniform4fv(loc_tint_icon, 1, glm::value_ptr(tint));
        glUniform1i(loc_in_colour_icon, inColour ? 1 : 0);
        applyClipUniforms(s_iconClipUniforms);
        glUniform1i(glGetUniformLocation(iconShader, "imageSampler"), 0);
        
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture);
        
        glBindVertexArray(guiVAO);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }

    void DrawIconUnsnapped(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint)
    {
        DrawTexturedQuad(texture, x, y, w, h, tint, false);
    }

    void DrawImage(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint)
    {
        DrawTexturedQuad(texture, x, y, w, h, tint, true);
    }
}

