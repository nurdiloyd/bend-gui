#pragma once

#include <glad/glad.h>
#include <glm/glm.hpp>
#include <string>
#include <functional>
#include <vector>

// The Windows headers define DrawText and LoadIcon as their A or W spellings,
// which would rename BendGUI's own in any file that includes them first.
#ifdef DrawText
#undef DrawText
#endif
#ifdef LoadIcon
#undef LoadIcon
#endif

namespace BendGUI {

// How a rounded rect's corner is curved. Every shape drawn with a radius takes
// one of these, and a plain number converts to one in the default profile, so
// a call that passes a radius draws as it always did.
//
// Superellipse is the corner BendGUI began with: an L4 superellipse
// (|x|^4 + |y|^4 = r^4) filling the radius square. It meets the straight edges
// with no step in curvature, but turns most of the quarter circle in its
// middle, 2.5 times as tightly as a circle of the same radius, so it reads as
// a square with its corners bent.
//
// Smooth is the continuous corner: a circular arc of `radius` in the middle,
// eased into each straight edge by a ramp whose curvature rises from zero to
// the arc's as a smoothstep of its arc length. Curvature and its rate of
// change are continuous everywhere (G3): there is no seam where the corner
// leaves the edge and none where the arc begins, and the corner is never
// tighter than its radius. `smoothing` is how much of the quarter turn the
// two ramps take between them, 0 to 1: 0 is a plain round corner, 1 leaves no
// arc at all, and the ramps leave the edges about radius * (1 + 0.8 *
// smoothing) from the corner. A ramp whose curvature only rises lands its
// arc a little further from the corner than a plain round one sits (there
// is no other way to join a straight edge to an arc without a curvature
// step), so the corner's middle is cut 7 % deeper at 0.6 and 21 % at 1. A
// radius or smoothing the rect has no room for is reduced to what fits: the
// radius to half the shorter side, then the smoothing so the ramps stay this
// side of the edge's middle. The curve is worked out per fragment in the
// panel shader (BendGUI.cpp, SmoothRoundedRectDistance), as an exact signed
// distance, so a border, an inner glow and the rounded clip all follow it.
struct Corner
{
    enum class Profile
    {
        Superellipse,
        Smooth
    };

    Profile profile;
    float radius;
    // The Smooth profile's ease, 0 to 1; unused by the Superellipse.
    float smoothing;

    // Implicit by design: a radius alone is a corner in the default profile.
    Corner(float radius = 0.0f);
    Corner(Profile profile, float radius, float smoothing);
};

// The smoothing a Smooth corner takes when given none: the ramps turn 27
// degrees each and the arc 36.
constexpr float DefaultCornerSmoothing = 0.6f;
Corner SmoothCorner(float radius, float smoothing = DefaultCornerSmoothing);
Corner SuperellipseCorner(float radius);
// The profile a plain radius converts to: Superellipse until set, which is
// how every caller drew before Smooth existed. An app sets it once, before
// it draws, to change every corner it names by radius alone.
void SetDefaultCorner(Corner::Profile profile, float smoothing = DefaultCornerSmoothing);
Corner::Profile GetDefaultCornerProfile();
float GetDefaultCornerSmoothing();

// Native Window UI APIs
struct NativeToolbarItem {
    std::string identifier;
    std::string systemSymbol;
    std::string tooltip;
    std::function<void()> onClick;
    bool isFlexibleSpace = false;
};

void InitNativeMacOSWindow(void* window, const std::vector<NativeToolbarItem>& items, glm::vec4 defaultBgColor);
// The window's own colours, for when the app's background changes after
// InitNativeMacOSWindow: the background the system shows before the first
// frame and while a resize catches up, and whether the system draws its own
// parts of the window (the title bar's buttons on macOS, the caption on
// Windows) dark or light.
void SetNativeWindowColors(void* window, glm::vec4 backgroundColor, bool isDark);
// Whether the system is in its dark appearance: macOS's Dark appearance (the
// app's, which SetNativeWindowColors does not change, as it sets only the
// window's), Windows' dark mode for apps. False where there is no telling.
bool IsSystemDark();
void UpdateToolbarItemIcon(void* window, const std::string& identifier, const std::string& newIcon);
void StartWindowDrag(void* window);
// What a double click on the window's title bar does, as the system's own
// setting says (macOS: Desktop & Dock, "Double-click a window's title bar
// to"): zoom the window, minimise it, or nothing. For a window whose bar is
// drawn by the app, not by the system; a no-op where the system's bar does it.
void ActOnTitleBarDoubleClick(void* window);
// Which click of a run the left button's latest press was, as the system
// counted it with its own double-click speed and distance: 1 for a single
// click, 2 for the second of a double one. 0 when there is no telling, or
// when that press was not made by the hand just now (input sent by an agent,
// which the system never sees). macOS only for now; 0 elsewhere.
int GetLeftPressClickCount();
// The corner to give a BendGUI shape the size of the window for its corners
// to follow the window's own rounded ones: a Smooth corner in the window's
// radius, since the system's corner is a continuous curve of that kind, or a
// square one (radius 0) where the window has square corners (full screen, or
// a platform that does not round them).
Corner GetWindowCorner(void* window);
// Asked while the user drags the window's edge or corner: `width` and `height`
// are the content size the system proposes, in points, and the function may
// move either to the size the window should take instead. `widthMoved` and
// `heightMoved` say which of the two the drag is changing. Called on the main
// thread, from inside the event poll; null stops asking. macOS only for now:
// elsewhere the window takes the size it is dragged to.
using WindowResizeSnap = std::function<void(float& width, float& height, bool widthMoved, bool heightMoved)>;
void SetWindowResizeSnap(void* window, WindowResizeSnap snap);
// Centres the system's window buttons (macOS's close, minimise and zoom) on a
// line `centreFromTop` points below the window's top, so they sit in the
// middle of an app-drawn bar of twice that height rather than where the
// system's toolbar would put them, and stands the close button's centre as
// far in from the window's left, so the bar's end is as far from it as its
// top and bottom are; the others keep the system's spacing after it. A
// fraction of a point is kept to the display's pixels. Kept through resizes
// and full screen.
// Nothing elsewhere: Windows has no system buttons in a window that draws its
// own title bar (UseOwnTitleBar), and the app draws them.
void SetWindowButtonsCentre(void* window, float centreFromTop);
// Puts back any button that moved from where SetWindowButtonsCentre put it
// without a notification to say so (AppKit sometimes lays the zoom button
// out again that way), and answers whether one had. Meant for every frame:
// a button in place costs a comparison.
bool KeepWindowButtonsPlaced(void* window);

// Windows: takes the system's title bar off the window, so what the app draws
// starts at the window's top edge, as macOS's full-size content view does.
// The window keeps its frame — the edges and corners that resize it, Snap,
// its shadow, the minimise and maximise animations — and the system still
// moves it: wherever `isCaption` answers true for a point, in window points
// from the client area's top left, the system is told the point is its
// caption, so a press there drags the window, a double click maximises or
// restores it, a right click opens its system menu, and the app never sees
// the press. The top edge's strip, a frame's width tall, resizes the window
// while it is not maximised. Asked on the main thread, from inside the event
// poll. The app draws the minimise, maximise and close buttons itself
// (MinimizeWindow, ToggleMaximizeWindow, CloseWindow). A no-op on macOS, where
// InitNativeMacOSWindow gives the window its full-size content view.
using CaptionTest = std::function<bool(float x, float y)>;
void UseOwnTitleBar(void* window, CaptionTest isCaption);
// Whether the platform's windows have the system's minimise, maximise and
// close buttons drawn over the app's own bar (macOS), or leave them to the app
// (Windows, once UseOwnTitleBar has taken the title bar off).
bool HasSystemWindowButtons(void* window);
// The window's own buttons, for an app that draws them. Each is posted to the
// window and done from the next event poll, as the system's buttons do, so the
// window does not change size halfway through a frame.
void MinimizeWindow(void* window);
void ToggleMaximizeWindow(void* window);
bool IsWindowMaximized(void* window);
void CloseWindow(void* window);
// How much of the window's top the system's border covers, in window points:
// the visible edge Windows 11 draws round a window lies outside the client
// area on its left, right and bottom, but over its top row once
// UseOwnTitleBar has brought the client area up to the window's top edge, so
// an app that stands its bar as far from the top as from the sides moves it
// down by this. 0 for a maximised window, which has no border, for a window
// that keeps the system's title bar, and on macOS.
float WindowTopBorderHeight(void* window);
// Windows: one glyph of the system's own icon font — Segoe Fluent Icons, or
// Segoe MDL2 Assets before Windows 11, which hold the title bar's minimise,
// maximise, restore and close glyphs — drawn by the system at `pixelSize`
// pixels an em, antialiased in grey, and cut to its ink: a texture, white with
// the ink in its alpha, for DrawIcon to tint, and its size in pixels, so it
// can be drawn a texel a pixel. 0 where there is neither font, and on macOS.
unsigned int LoadSystemIconGlyph(unsigned int codepoint, int pixelSize, int& outWidth, int& outHeight);
// Whether a button or a field (DrawButton, DrawInput) was drawn over this
// point, in window points, in the last frame that ended: for a hit test asked
// between frames, such as UseOwnTitleBar's, to leave what can be clicked to
// the app. Its layer, and whether a layer above covered it, are not asked.
bool IsOverWidget(float x, float y);

// Context initialization
void Init(const std::string &defaultFontPath =
              "bend-gui-source/assets/fonts/Roboto-Regular.ttf",
          float defaultFontSize = 24.0f);
void Shutdown();

// The highlight behind selected text, in a text field and in selectable text.
// BendGUI knows no theme of its own, so whoever runs it hands it one.
void SetTextSelectionColor(glm::vec4 color);

// Per-frame
void SetWindowSizeLimits(void* window, int minW, int minH);
void BeginFrame(int screenWidth, int screenHeight, int fbWidth, int fbHeight,
                double mouseX, double mouseY, bool leftMouseDown);
void EndFrame();

// What a whole frame drew and measured, counted as it goes: the host reads
// the last frame's after EndFrame (editor-performance.md M0 c in Ghost
// Engine), since a GL call counted from outside cannot tell a panel from a
// text. Plain counts, a few additions a frame, kept whether read or not.
struct FrameStats
{
    long long panels = 0;             // rounded shapes drawn: panels, holes, glows, shadows, strips
    long long culledPanels = 0;       // shapes a scroll view left out
    long long texts = 0;              // text strings drawn
    long long textCharacters = 0;     // their bytes
    long long charactersMeasured = 0; // bytes walked to measure a width, in drawing and in wrapping
    long long wrapTexts = 0;          // WrapText calls
    long long wrappedLines = 0;       // the lines the wrapping ones made
    long long icons = 0;              // icons and images drawn
    long long curves = 0;             // curves drawn
    long long layers = 0;             // layers opened
};
const FrameStats& LastFrameStats();

// The cursor the frame that ended last asked for, by what was under the
// pointer: an arrow, a hand over a button, an I-beam over a field. EndFrame
// sets it on the window; an app whose window is another process's (it draws
// into a picture that one shows) reads it here and hands it over.
enum class CursorShape
{
    Arrow,
    Hand,
    IBeam
};
CursorShape GetCursorShape();
// A shape shown where a frame of this GUI's would show the arrow, for an app
// that draws another's picture in its window: over that picture the cursor is
// whatever the other asked for. Kept until it is set again; Arrow takes it
// back.
void SetCursorShapeElsewhere(CursorShape shape);
// The pointer as BeginFrame was handed it, in window points, and its left
// button: down now, and pressed this frame (down now, up the frame before).
// For a widget the caller builds of its own, such as a field dragged across.
double PointerX();
double PointerY();
bool IsLeftMouseDown();
bool WasLeftMousePressed();

// INPUT SOURCES. A window can be driven by two hands at once — the user, and a
// program driving the rest of it — so its widgets can be drawn under one of two
// sources, each with a pointer, button edges and a wheel of its own. The frame
// is begun with the base source's pointer (BeginFrame); the other's is handed
// in beside it, once a frame. Widgets drawn between BeginInputSource(n) and
// EndInputSource() read source n. A field takes the keys of the source it was
// focused from: ProcessKey, ProcessChar and ProcessScroll say which source an
// event came from, and -1, "whichever", is what a caller with one hand passes.
constexpr int BaseInputSource = 0;
constexpr int SecondInputSource = 1;
void SetInputSourcePointer(int source, double mouseX, double mouseY, bool leftMouseDown);
void BeginInputSource(int source);
void EndInputSource();

// Drawing on a frame that EndFrame already finished, before it is presented:
// the blend and depth state BeginFrame sets, and put back after. The window's
// size is the one the frame was begun with, and the input state is left
// alone, so what is drawn here is only drawn — for a layer that must stay out
// of something read from the frame in between, such as a screenshot.
void BeginOverlay();
void EndOverlay();

// Core Drawing. A rounded rect's `corner` is a Corner above; a plain radius
// is one in the default profile.
void DrawPanel(float x, float y, float w, float h, glm::vec4 color, Corner corner = Corner(), float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f));
// Inverse of DrawPanel: fills OUTSIDE the rounded rect with `color` (plus the
// border ring), leaving the interior transparent. Draw over content rendered
// as a plain rect to mask it into the same corner shape as DrawPanel.
void DrawPanelHole(float x, float y, float w, float h, glm::vec4 color, Corner corner = Corner(), float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f));
// An inner glow over the same rounded rect as DrawPanel: `glowColor` at the
// edge, fading to nothing `glowWidth` points inwards, and nothing outside the
// shape. It is an overlay, drawn after whatever fills the rect — a panel, a
// button, the 3D viewport — so any of them can glow without a flag of its own.
// `inset` moves where the glow starts that far inside the edge; pass the
// border's width to have it begin where a bordered panel's ring ends.
void DrawInnerGlow(float x, float y, float w, float h, glm::vec4 glowColor, float glowWidth, Corner corner = Corner(), float inset = 0.0f);
// A soft shadow of the same rounded rect as DrawPanel, moved down by
// `offsetY` and blurred `blur` points out past its edge (and as far in).
// Drawn before the panel it belongs to, which covers its middle.
void DrawDropShadow(float x, float y, float w, float h, glm::vec4 shadowColor, float blur, float offsetY = 0.0f, Corner corner = Corner());
// A colour picker's fields, each the same rounded rect as DrawPanel, drawn
// in the GUI's own colour space. The saturation-value square of the hue
// `hueColor` (its RGB at full saturation and value): white at the top left,
// the hue at the top right, black along the bottom. Every hue, red to red,
// left to right. And `opaqueColor`'s RGB from transparent on the left to
// opaque on the right, over a light checkerboard.
void DrawSaturationValueField(float x, float y, float w, float h, glm::vec4 hueColor, Corner corner = Corner(),
                              float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f));
void DrawHueStrip(float x, float y, float w, float h, Corner corner = Corner(), float borderWidth = 0.0f,
                  glm::vec4 borderColor = glm::vec4(0.0f));
void DrawAlphaStrip(float x, float y, float w, float h, glm::vec4 opaqueColor, Corner corner = Corner(),
                    float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f));
// A colour as a swatch: `color` at its own alpha over the alpha strip's
// checkerboard, so a see-through colour shows as one.
void DrawColorSwatch(float x, float y, float w, float h, glm::vec4 color, Corner corner = Corner(),
                     float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f));
// `affectsCursor` false leaves the pointer as it is over the button rather
// than showing the hand: for a button that is not one to look at, such as the
// dim behind a popup that a click outside the popup dismisses.
bool DrawButton(float x, float y, float w, float h, glm::vec4 color,
                glm::vec4 hoverColor, Corner corner = Corner(), float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f), bool* outHovered = nullptr,
                bool affectsCursor = true);

// The text scale DrawButtonWithText and DrawInput take when given none.
constexpr float DefaultTextScale = 0.45f;

// DrawButton with a line of text centred on it, horizontally and on the
// cap-height line GetCenteredTextBaseline gives, as DrawInput places its own
// text; text wider than the button ends in an ellipsis.
bool DrawButtonWithText(float x, float y, float w, float h, const std::string& text, glm::vec4 color,
                        glm::vec4 hoverColor, glm::vec4 textColor, float scale = DefaultTextScale, Corner corner = Corner(),
                        float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f), bool* outHovered = nullptr,
                        bool affectsCursor = true);

// LAYERS: which widget the pointer belongs to where things overlap.
//
// Every widget belongs to a layer: the one whose BeginLayer/EndLayer it is
// drawn between, or the base layer when none is open. A layer says which parts
// of the window it covers (OccupyRect). Where the pointer is on a covered part,
// only the covering layer and the layers above it see it: every widget of a
// layer below — a button, a field, a scroll view, selectable text — is neither
// hovered, nor clicked, nor scrolled, and a press that began there is no click
// for one. Widgets of one layer do not hide each other; nothing is covered
// that no layer says it covers.
//
// A layer's place is the order its BeginLayer is first called in a frame —
// later is above — and it is known by its id, not by where it is in the code,
// so the order holds however the rest of the frame changes. Immediate mode
// draws what is below before what is above, so what each layer covers and
// where it stands are recorded for the next frame and asked then: a layer that
// appears covers from its second frame, and one that stops being drawn stops
// covering a frame later. A layer seen for the first time is above every
// other. To be in front, open a layer; being drawn later is not enough.
void BeginLayer(const std::string& id);
void EndLayer();
void OccupyRect(float x, float y, float w, float h);

// Whether the pointer is on this rectangle as a widget drawn here would see
// it: inside it, and not covered by a layer above
// the current one. For a caller that reads hover without a widget (a row
// that shows its delete button while hovered), so it is hidden by what hides
// widgets.
bool IsPointerOver(float x, float y, float w, float h);
// How far an input's text, placeholder and caret sit in from its left edge
// (7 until set; the editor sets it from its theme every frame), and how near
// its right edge they may run.
void SetInputTextInsetLeft(float inset);
float GetInputTextInsetLeft();
constexpr float InputTextInsetRight = 10.0f;
// The input drawn with `buffer` takes no more than `maxCharacters` UTF-8
// characters: a key past them types nothing and a paste keeps what fits. One
// input at a time is limited, the last one named; the text it already holds is
// left as it is.
void LimitInputCharacters(const std::string& buffer, int maxCharacters);
bool DrawInput(float x, float y, float w, float h, std::string &buffer,
               glm::vec4 bgColor, glm::vec4 textColor, Corner corner = Corner(), float borderWidth = 0.0f, glm::vec4 borderColor = glm::vec4(0.0f), const std::string& placeholder = "", float scale = DefaultTextScale);

// A field whose text WRAPS onto as many lines as it needs, for text longer
// than a line, such as a card's: the caller makes it as tall as
// MeasureInputWrapped says (plus whatever padding it wants), so it grows a
// line at a time as it is typed into. It is the same field as DrawInput in
// all else: known by its buffer, keys and characters from ProcessKey and
// ProcessChar, Enter submits, and a click or a drag puts the cursor or the
// selection where it lands, on whichever line. Its lines sit one under
// another `lineHeight` apart, the block of them centred in the field.
float MeasureInputWrapped(const std::string& buffer, float w, float lineHeight, float scale = DefaultTextScale);
bool DrawInputWrapped(float x, float y, float w, float h, std::string& buffer, glm::vec4 bgColor, glm::vec4 textColor,
                      float lineHeight, Corner corner = Corner(), float borderWidth = 0.0f,
                      glm::vec4 borderColor = glm::vec4(0.0f), const std::string& placeholder = "",
                      float scale = DefaultTextScale);

// A plain rect that goes from `topColor` at its top edge to `bottomColor` at
// its bottom: for a fade over the end of a list, such as the edge of a scroll
// view under its buttons. One panel draw, blended per fragment by the panel
// shader, eased (a Gaussian rising to the bottom) so neither end shows as a line where it starts
// or stops.
void DrawGradientVertical(float x, float y, float w, float h, glm::vec4 topColor, glm::vec4 bottomColor);

void DrawSeparatorHorizontal(float x, float y, float w, float thickness, glm::vec4 color);
void DrawSeparatorVertical(float x, float y, float h, float thickness, glm::vec4 color);

// A stroked curve: the cubic Bezier from `start` to `end` that leaves `start`
// toward `startHandle` and comes into `end` from `endHandle`, in window
// points, `width` points wide in `color`. A straight line is a curve whose
// handles lie on it. Its edges and its two square ends are anti-aliased as a
// panel's edge is, each fragment measured from the line through the stroke's
// middle; it is not snapped to the pixel grid, which a curve leaves, and it
// is never thinner than one physical pixel, as a border is not. With
// `dashLength` above zero it is drawn as dashes that long with `gapLength`
// between them, counted along the curve from `start` and moved toward `end`
// by `dashPhase`: a phase that grows from frame to frame runs the dashes
// along it. A scroll view and a rounded clip cut it as they cut every shape.
void DrawCurve(glm::vec2 start, glm::vec2 startHandle, glm::vec2 endHandle, glm::vec2 end, float width,
               glm::vec4 color, float dashLength = 0.0f, float gapLength = 0.0f, float dashPhase = 0.0f);

void ProcessChar(unsigned int codepoint, int source = -1);
void ProcessKey(int key, int action, int source = -1);
void ProcessScroll(double xoffset, double yoffset, int source = -1);

// True while a text input widget currently holds keyboard focus (i.e. typing
// goes into that field). Callers outside the GUI use this to decide whether
// keystrokes should be treated as game input instead of text entry.
bool IsAnyInputActive(int source = -1);

// True while THIS buffer is the focused one. A caller that keeps a field in
// sync with a value it does not own needs this: the buffer is what the user is
// typing into while it holds focus, and refreshing it from underneath would eat
// the keystroke. Identity is the buffer's address, the same way DrawInput
// tracks focus, so pass the very string that was drawn.
bool IsInputActive(const std::string& buffer);

// Hands the keyboard to the field drawn with this buffer, as a click on it
// would, with the cursor at the end of its text: for a field that is to be
// typed into the moment it appears, such as a palette's filter.
// The field takes the keys of `source`; -1 is the source being drawn in.
void FocusInput(std::string& buffer, int source = -1);

// Takes the keyboard back from whichever field holds it. A field that stops
// being drawn while it holds focus keeps it otherwise, and every caller that
// asks IsAnyInputActive goes on being told the keys are a field's.
void ClearInputFocus();

void BeginScrollView(float x, float y, float w, float h, float& scrollY, float contentHeight);
void EndScrollView();
// Everything drawn between these — panels, text, icons — is cut to the rounded
// rect, by the same corner curve and the same anti-aliased edge as DrawPanel,
// so content scrolled under a rounded panel follows its corners rather than a
// straight scissor. A scroll view's scissor still applies inside it. One at a
// time: a second Begin replaces the first rather than nesting in it.
void BeginRoundedClip(float x, float y, float w, float h, Corner corner);
void EndRoundedClip();
// Everything drawn between these — panels and their shadows, text, icons,
// pictures, curves — turned by `radians` about (centreX, centreY), clockwise
// on the screen for a positive turn: a card held in a drag, tilted. Only what
// is drawn turns: a widget's hit test, the rect it records and a scroll
// view's scissor stay where they were unturned, and a rounded clip begun
// inside turns with what it cuts. One at a time; a frame begins unturned.
void BeginRotation(float centreX, float centreY, float radians);
void EndRotation();
enum class TextWrapMode {
    None,
    Wrap,
    Ellipsis
};

// Text is UTF-8. The font is baked for Basic Latin, Latin-1 and Latin
// Extended-A (U+0020 to U+017F: Turkish ç ğ ı İ ö ş ü among them); a character
// outside that is skipped, drawn as nothing and measured as no width.
bool LoadFont(const std::string &fontPath, float fontSize);
// Another font beside the default, baked the same way: its handle for
// UseFont, or -1 when it cannot be read. A game's own face, say. The same
// path at the same size answers the handle it had, baked once: a game the
// editor loads again on every build asks again without growing the atlases.
int AddFont(const std::string &fontPath, float fontSize);
// The font text is drawn and measured in from here until the frame ends or
// another is chosen: 0 is the default, and a handle AddFont gave none of is
// the default too. Every frame starts in the default.
void UseFont(int font);
int CurrentFontIndex();
// Reads the UTF-8 sequence starting at byte `index` of `text` into `codepoint`
// and answers how many bytes it is. A byte that starts no valid sequence is read
// as one byte of U+FFFD, so stepping by the answer always moves forward.
size_t DecodeUtf8(const std::string &text, size_t index, unsigned int &codepoint);
void DrawText(const std::string &text, float x, float y, float scale,
              glm::vec4 color);
void DrawSelectableTextMultiline(const std::string& id, const std::vector<std::string>& lines, float x, float y, float w, float lineH, float scale, glm::vec4 color);
unsigned int LoadIcon(const std::string& path);
void DrawIcon(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint = glm::vec4(1.0f));
// DrawIcon without snapping the rectangle to whole pixels: for an icon whose
// size or place changes a little every frame, which snapped would move in
// one-pixel steps. Snapped is sharper for one that holds still.
void DrawIconUnsnapped(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint = glm::vec4(1.0f));
// A picture LoadIcon read, drawn in its own colours times the tint (an icon
// is a template drawn in the tint alone), unsnapped as DrawIconUnsnapped: a
// logo, say.
void DrawImage(unsigned int texture, float x, float y, float w, float h, glm::vec4 tint = glm::vec4(1.0f));
float GetTextWidth(const std::string &text, float scale = 1.0f);
// The baseline DrawText needs for its text to sit optically centred on
// `centerY`. The baseline is not the middle of the letters, and how far they
// rise above it depends on the font and the scale, so a fixed offset only ever
// centres one size of one font. What is centred is the cap-height box - the top
// of a capital down to the baseline - which does not depend on the string, so a
// column of labels shares one baseline whatever letters are in them.
float GetCenteredTextBaseline(float centerY, float scale = 1.0f);
std::vector<std::string> WrapText(const std::string& text, float maxWidth, float scale = 1.0f, TextWrapMode mode = TextWrapMode::Wrap);

} // namespace BendGUI
