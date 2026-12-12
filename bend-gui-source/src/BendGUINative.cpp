// BendGUI's native window hooks everywhere but macOS, where BendGUIMacOS.mm
// defines them (windows-port.md D7). bend-gui's CMakeLists compiles this file
// or the .mm, never both.
//
// On Windows the window is decorated — the system's frame, its resize edges,
// shadow, Snap and animations — and its colours are set through DWM. An app
// that draws its own bar (the editor) takes the title bar off with
// UseOwnTitleBar: the window's procedure is wrapped so the client area reaches
// the window's top, and the hit test names the app's empty bar the caption,
// so the system still drags, maximises and snaps the window by it. There is no
// toolbar to update, and the window's corners are the system's.
//
// The order of the includes is load-bearing on Windows: <windows.h> before
// BendGUI.h, whose glad.h would otherwise define APIENTRY first, and GLFW's
// native header last.

#ifdef _WIN32
#include <windows.h>
#include <windowsx.h>
#include <dwmapi.h>
#endif

#include "BendGUI.h"

#include <GLFW/glfw3.h>
#ifdef _WIN32
#define GLFW_EXPOSE_NATIVE_WIN32
#include <GLFW/glfw3native.h>
#endif

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <iostream>
#include <vector>

namespace BendGUI
{
#ifdef _WIN32
    namespace
    {
        // DWM's attribute numbers, spelled out: dark mode is Windows 10 20H1
        // and later, the caption and border colours Windows 11. An attribute
        // the system does not know is refused with E_INVALIDARG and changes
        // nothing, so each is simply tried.
        const DWORD kUseImmersiveDarkMode = 20;
        const DWORD kBorderColor = 34;
        const DWORD kCaptionColor = 35;
        // Windows 11's: how thick the window's visible border is, in pixels.
        const DWORD kVisibleFrameBorderThickness = 37;

        BYTE ColorChannel(float value)
        {
            float clamped = value < 0.0f ? 0.0f : (value > 1.0f ? 1.0f : value);
            return static_cast<BYTE>(clamped * 255.0f + 0.5f);
        }

        // What the system answered, for the log.
        std::string Answer(HRESULT result)
        {
            if (SUCCEEDED(result))
            {
                return "ok";
            }
            char text[16];
            snprintf(text, sizeof(text), "0x%08lX", static_cast<unsigned long>(result));
            return text;
        }

        // UseOwnTitleBar's window: GLFW's procedure, which every message the
        // wrapper does not answer itself goes on to, and the app's caption test.
        struct OwnTitleBar
        {
            HWND handle = nullptr;
            GLFWwindow* window = nullptr;
            WNDPROC systemProcedure = nullptr;
            CaptionTest isCaption;
        };
        OwnTitleBar s_ownTitleBar;

        // How thick the frame's resize edge is at the window's DPI, in pixels:
        // what the system keeps outside a restored window's client area on its
        // left, right and bottom, and lets a maximised window hang off the
        // screen by on every side.
        int ResizeEdgeThickness(HWND handle, bool isVertical)
        {
            UINT dpi = GetDpiForWindow(handle);
            int frame = GetSystemMetricsForDpi(isVertical ? SM_CYSIZEFRAME : SM_CXSIZEFRAME, dpi);
            return frame + GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        }

        LRESULT CALLBACK OwnTitleBarProcedure(HWND handle, UINT message, WPARAM wParam, LPARAM lParam)
        {
            WNDPROC systemProcedure = s_ownTitleBar.systemProcedure;
            if (message == WM_NCCALCSIZE && wParam == TRUE)
            {
                // The system's client area, less the caption and the top edge:
                // the sides and the bottom keep their frame, which on Windows
                // 10 and 11 is invisible and resizes the window. A maximised
                // window hangs off the screen by its frame, so its top is
                // brought back down by as much, or the bar would be cut.
                NCCALCSIZE_PARAMS* sizes = reinterpret_cast<NCCALCSIZE_PARAMS*>(lParam);
                LONG windowTop = sizes->rgrc[0].top;
                LRESULT result = CallWindowProcW(systemProcedure, handle, message, wParam, lParam);
                if (result != 0)
                {
                    return result;
                }
                sizes->rgrc[0].top = windowTop;
                if (IsZoomed(handle))
                {
                    sizes->rgrc[0].top += ResizeEdgeThickness(handle, true);
                }
                return 0;
            }
            if (message == WM_NCHITTEST)
            {
                // The frame's edges and corners are the system's answer; inside
                // the client area the top strip resizes a restored window, the
                // app's empty bar is the caption, and the rest is the app's.
                LRESULT hit = CallWindowProcW(systemProcedure, handle, message, wParam, lParam);
                if (hit != HTCLIENT)
                {
                    return hit;
                }
                POINT point = {GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)};
                ScreenToClient(handle, &point);
                if (!IsZoomed(handle) && point.y < ResizeEdgeThickness(handle, true))
                {
                    return HTTOP;
                }
                float scaleX = 1.0f;
                float scaleY = 1.0f;
                glfwGetWindowContentScale(s_ownTitleBar.window, &scaleX, &scaleY);
                float pointX = static_cast<float>(point.x) / (scaleX > 0.0f ? scaleX : 1.0f);
                float pointY = static_cast<float>(point.y) / (scaleY > 0.0f ? scaleY : 1.0f);
                if (s_ownTitleBar.isCaption && s_ownTitleBar.isCaption(pointX, pointY))
                {
                    return HTCAPTION;
                }
                return HTCLIENT;
            }
            if (message == WM_NCACTIVATE)
            {
                // -1: the system does not paint the caption it would draw when
                // the window gains or loses focus, which there is none of now.
                return CallWindowProcW(systemProcedure, handle, message, wParam, -1);
            }
            return CallWindowProcW(systemProcedure, handle, message, wParam, lParam);
        }

        void PostSystemCommand(void* window, WPARAM command)
        {
            HWND handle = glfwGetWin32Window(static_cast<GLFWwindow*>(window));
            if (handle != nullptr)
            {
                PostMessageW(handle, WM_SYSCOMMAND, command, 0);
            }
        }
    }
#endif

    void InitNativeMacOSWindow(void* window, const std::vector<NativeToolbarItem>& items, glm::vec4 defaultBgColor)
    {
        (void)items;
#ifdef _WIN32
        HWND handle = glfwGetWin32Window(static_cast<GLFWwindow*>(window));
        if (handle == nullptr)
        {
            return;
        }
        BOOL darkMode = TRUE;
        COLORREF background = RGB(ColorChannel(defaultBgColor.r), ColorChannel(defaultBgColor.g),
                                  ColorChannel(defaultBgColor.b));
        HRESULT darkResult = DwmSetWindowAttribute(handle, kUseImmersiveDarkMode, &darkMode, sizeof(darkMode));
        HRESULT captionResult = DwmSetWindowAttribute(handle, kCaptionColor, &background, sizeof(background));
        HRESULT borderResult = DwmSetWindowAttribute(handle, kBorderColor, &background, sizeof(background));
        // std::cout, which the engine's log tees into engine_execution.log:
        // BendGUI knows nothing of the engine.
        std::cout << "[BendGUI] DWM dark caption applied (dark mode " << Answer(darkResult) << ", caption "
                  << Answer(captionResult) << ", border " << Answer(borderResult) << ")" << std::endl;
#else
        (void)window;
        (void)defaultBgColor;
#endif
    }

    void SetNativeWindowColors(void* window, glm::vec4 backgroundColor, bool isDark)
    {
#ifdef _WIN32
        HWND handle = glfwGetWin32Window(static_cast<GLFWwindow*>(window));
        if (handle == nullptr)
        {
            return;
        }
        BOOL darkMode = isDark ? TRUE : FALSE;
        COLORREF background = RGB(ColorChannel(backgroundColor.r), ColorChannel(backgroundColor.g),
                                  ColorChannel(backgroundColor.b));
        DwmSetWindowAttribute(handle, kUseImmersiveDarkMode, &darkMode, sizeof(darkMode));
        DwmSetWindowAttribute(handle, kCaptionColor, &background, sizeof(background));
        DwmSetWindowAttribute(handle, kBorderColor, &background, sizeof(background));
#else
        (void)window;
        (void)backgroundColor;
        (void)isDark;
#endif
    }

    bool IsSystemDark()
    {
#ifdef _WIN32
        // Settings > Personalization > Colors > "Choose your app mode": 0 for
        // dark. Absent before Windows 10 1809, which has no dark mode.
        DWORD usesLightTheme = 1;
        DWORD size = sizeof(usesLightTheme);
        LSTATUS result = RegGetValueW(HKEY_CURRENT_USER,
                                      L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                                      L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &usesLightTheme, &size);
        return result == ERROR_SUCCESS && usesLightTheme == 0;
#else
        return false;
#endif
    }

    void UpdateToolbarItemIcon(void* window, const std::string& identifier, const std::string& newIcon)
    {
        (void)window;
        (void)identifier;
        (void)newIcon;
    }

    void StartWindowDrag(void* window)
    {
        (void)window;
    }

    void ActOnTitleBarDoubleClick(void* window)
    {
        // The system's caption takes its own double click.
        (void)window;
    }

    int GetLeftPressClickCount()
    {
        return 0;
    }

    Corner GetWindowCorner(void* window)
    {
        (void)window;
        return SmoothCorner(0.0f);
    }

    void SetWindowResizeSnap(void* window, WindowResizeSnap snap)
    {
        // Not yet: Windows would ask it from the window's WM_SIZING.
        (void)window;
        (void)snap;
    }

    void SetWindowButtonsCentre(void* window, float centreFromTop)
    {
        (void)window;
        (void)centreFromTop;
    }

    bool KeepWindowButtonsPlaced(void* window)
    {
        (void)window;
        return false;
    }

    void UseOwnTitleBar(void* window, CaptionTest isCaption)
    {
#ifdef _WIN32
        GLFWwindow* glfwWindow = static_cast<GLFWwindow*>(window);
        HWND handle = glfwGetWin32Window(glfwWindow);
        if (handle == nullptr)
        {
            return;
        }
        s_ownTitleBar.isCaption = std::move(isCaption);
        if (s_ownTitleBar.handle == handle)
        {
            return;
        }
        s_ownTitleBar.handle = handle;
        s_ownTitleBar.window = glfwWindow;
        s_ownTitleBar.systemProcedure = reinterpret_cast<WNDPROC>(
            SetWindowLongPtrW(handle, GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(&OwnTitleBarProcedure)));
        // The frame is worked out again at once, the client area growing over
        // where the caption was.
        SetWindowPos(handle, nullptr, 0, 0, 0, 0,
                     SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER | SWP_NOOWNERZORDER | SWP_NOACTIVATE);
        std::cout << "[BendGUI] The window draws its own title bar" << std::endl;
#else
        (void)window;
        (void)isCaption;
#endif
    }

    bool HasSystemWindowButtons(void* window)
    {
#ifdef _WIN32
        HWND handle = glfwGetWin32Window(static_cast<GLFWwindow*>(window));
        return handle == nullptr || handle != s_ownTitleBar.handle;
#else
        (void)window;
        return true;
#endif
    }

    void MinimizeWindow(void* window)
    {
#ifdef _WIN32
        PostSystemCommand(window, SC_MINIMIZE);
#else
        glfwIconifyWindow(static_cast<GLFWwindow*>(window));
#endif
    }

    void ToggleMaximizeWindow(void* window)
    {
#ifdef _WIN32
        PostSystemCommand(window, IsWindowMaximized(window) ? SC_RESTORE : SC_MAXIMIZE);
#else
        if (IsWindowMaximized(window))
        {
            glfwRestoreWindow(static_cast<GLFWwindow*>(window));
        }
        else
        {
            glfwMaximizeWindow(static_cast<GLFWwindow*>(window));
        }
#endif
    }

    bool IsWindowMaximized(void* window)
    {
        return glfwGetWindowAttrib(static_cast<GLFWwindow*>(window), GLFW_MAXIMIZED) == GLFW_TRUE;
    }

    float WindowTopBorderHeight(void* window)
    {
#ifdef _WIN32
        HWND handle = glfwGetWin32Window(static_cast<GLFWwindow*>(window));
        if (handle == nullptr || handle != s_ownTitleBar.handle || IsZoomed(handle))
        {
            return 0.0f;
        }
        // Before Windows 11 there is no such attribute; Windows 10's border
        // is a pixel too.
        UINT borderPixels = 1;
        UINT answered = 0;
        if (SUCCEEDED(DwmGetWindowAttribute(handle, kVisibleFrameBorderThickness, &answered, sizeof(answered))))
        {
            borderPixels = answered;
        }
        float scaleX = 1.0f;
        float scaleY = 1.0f;
        glfwGetWindowContentScale(static_cast<GLFWwindow*>(window), &scaleX, &scaleY);
        return static_cast<float>(borderPixels) / std::max(scaleY, 1.0f);
#else
        (void)window;
        return 0.0f;
#endif
    }

    void CloseWindow(void* window)
    {
#ifdef _WIN32
        // What the system's close button sends: GLFW takes it as a request to
        // close, as it takes Alt+F4.
        PostSystemCommand(window, SC_CLOSE);
#else
        glfwSetWindowShouldClose(static_cast<GLFWwindow*>(window), GLFW_TRUE);
#endif
    }

    unsigned int LoadSystemIconGlyph(unsigned int codepoint, int pixelSize, int& outWidth, int& outHeight)
    {
        outWidth = 0;
        outHeight = 0;
#ifdef _WIN32
        if (pixelSize <= 0 || codepoint > 0xFFFF)
        {
            return 0;
        }
        // A square twice the em, so nothing of the glyph is cut, drawn by GDI
        // white on black in grey antialiasing, as the system draws its own.
        int side = (pixelSize * 2) + 4;
        HDC screen = GetDC(nullptr);
        HDC context = CreateCompatibleDC(screen);
        ReleaseDC(nullptr, screen);
        BITMAPINFO bitmapInfo = {};
        bitmapInfo.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
        bitmapInfo.bmiHeader.biWidth = side;
        bitmapInfo.bmiHeader.biHeight = -side;
        bitmapInfo.bmiHeader.biPlanes = 1;
        bitmapInfo.bmiHeader.biBitCount = 32;
        bitmapInfo.bmiHeader.biCompression = BI_RGB;
        void* bits = nullptr;
        HBITMAP bitmap = CreateDIBSection(context, &bitmapInfo, DIB_RGB_COLORS, &bits, nullptr, 0);
        if (bitmap == nullptr || bits == nullptr)
        {
            DeleteDC(context);
            return 0;
        }
        HGDIOBJ previousBitmap = SelectObject(context, bitmap);

        // The first of the faces the system has: GDI hands back another face
        // for one it lacks, so the face it chose is read back and compared.
        const wchar_t* faces[] = {L"Segoe Fluent Icons", L"Segoe MDL2 Assets"};
        HFONT font = nullptr;
        HGDIOBJ previousFont = nullptr;
        for (const wchar_t* face : faces)
        {
            HFONT candidate = CreateFontW(-pixelSize, 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
                                          OUT_TT_PRECIS, CLIP_DEFAULT_PRECIS, ANTIALIASED_QUALITY, DEFAULT_PITCH, face);
            if (candidate == nullptr)
            {
                continue;
            }
            HGDIOBJ previous = SelectObject(context, candidate);
            wchar_t chosen[LF_FACESIZE] = {};
            GetTextFaceW(context, LF_FACESIZE, chosen);
            if (lstrcmpiW(chosen, face) == 0)
            {
                font = candidate;
                previousFont = previous;
                break;
            }
            SelectObject(context, previous);
            DeleteObject(candidate);
        }

        unsigned int texture = 0;
        if (font != nullptr)
        {
            SetTextColor(context, RGB(255, 255, 255));
            SetBkMode(context, TRANSPARENT);
            wchar_t text[2] = {static_cast<wchar_t>(codepoint), 0};
            RECT box = {0, 0, side, side};
            DrawTextW(context, text, 1, &box, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_NOPREFIX);
            GdiFlush();

            // Cut to the ink: the grey is in every colour channel.
            const uint32_t* pixels = static_cast<const uint32_t*>(bits);
            int left = side;
            int top = side;
            int right = -1;
            int bottom = -1;
            for (int row = 0; row < side; ++row)
            {
                for (int column = 0; column < side; ++column)
                {
                    if ((pixels[row * side + column] & 0xFFu) != 0)
                    {
                        left = std::min(left, column);
                        right = std::max(right, column);
                        top = std::min(top, row);
                        bottom = std::max(bottom, row);
                    }
                }
            }
            if (right >= left && bottom >= top)
            {
                int width = right - left + 1;
                int height = bottom - top + 1;
                std::vector<unsigned char> rgba(static_cast<size_t>(width) * static_cast<size_t>(height) * 4u, 255);
                for (int row = 0; row < height; ++row)
                {
                    for (int column = 0; column < width; ++column)
                    {
                        uint32_t pixel = pixels[(top + row) * side + (left + column)];
                        rgba[(static_cast<size_t>(row) * width + column) * 4u + 3u] = static_cast<unsigned char>(pixel & 0xFFu);
                    }
                }
                GLuint handle = 0;
                glGenTextures(1, &handle);
                glBindTexture(GL_TEXTURE_2D, handle);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
                glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
                glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, width, height, 0, GL_RGBA, GL_UNSIGNED_BYTE, rgba.data());
                glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
                texture = handle;
                outWidth = width;
                outHeight = height;
            }
            SelectObject(context, previousFont);
            DeleteObject(font);
        }

        SelectObject(context, previousBitmap);
        DeleteObject(bitmap);
        DeleteDC(context);
        return texture;
#else
        (void)codepoint;
        (void)pixelSize;
        return 0;
#endif
    }
}
