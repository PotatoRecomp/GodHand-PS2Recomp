// The OPTIONS screen's items drawn with the SDK's ImGui: God Hand: Rearmed's screen item drawing (GPL-3) redone for
// ImGui 1.91, which makes no textures or font sizes during a
// frame. The fonts (two sizes each) and the pictures go into ImGui's font atlas before the renderer builds it, so the
// three renderers draw them with no code of their own; a picture is decoded (WIC) at the size it is drawn at.
#include "screen_draw.h"

#include "core/log.h"

#include <imgui.h>
#include <imgui_internal.h> // ImTextCharFromUtf8

#ifdef PS2RECOMP_ANDROID
#include "android/android_host.h"
#include "app/app.h"
#else
#define NOMINMAX
#include <windows.h>
#include <wincodec.h>
#endif

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <mutex>

namespace screen_draw
{
    namespace
    {
        struct Picture
        {
            std::string path;
            float share = 0.0f; // of the screen's height
            int w = 0, h = 0;
            std::vector<uint8_t> rgba; // decoded once, kept for the next atlas (a renderer switch)
            bool tried = false;
            int rect = -1;
            ImVec2 uv0, uv1;
        };
        struct Font
        {
            std::string path;
#ifdef PS2RECOMP_ANDROID
            std::vector<uint8_t> ttf;
#endif
            ImFont *sizes[2] = {};
            float capRatio = 0.7f;
        };
        constexpr float kFontSizes[2] = {24.0f, 52.0f};

        std::vector<Picture> g_pictures;
        std::vector<Font> g_fonts;
        std::string g_backdrop;

        std::mutex g_lock; // the items (EE thread) against the draw (UI thread)
        std::vector<screen::Item> g_items;
        std::string g_strings;
        float g_wallAlpha = 0.0f, g_wallBright = 0.0f;
        std::atomic<bool> g_active{false};
        int g_stale = 0;
        constexpr int kStaleLimit = 30; // presents without a new list: the screen went without clearing it

        float g_lastTextEnd = 0.0f, g_lastLeft = 0.0f;

        // A PNG or JPEG as straight-alpha RGBA, height at most `height` (0: its own).
        bool decode(const std::string &path, int height, std::vector<uint8_t> &rgba, int &w, int &h)
        {
#ifdef PS2RECOMP_ANDROID
            return ps2::android_host::DecodeAssetRgba(path.c_str(), height, rgba, w, h);
#else
            const HRESULT com = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
            bool ok = false;
            IWICImagingFactory *factory = nullptr;
            IWICBitmapDecoder *decoder = nullptr;
            IWICBitmapFrameDecode *frame = nullptr;
            IWICFormatConverter *premultiplied = nullptr, *straight = nullptr;
            IWICBitmapScaler *scaler = nullptr;
            const std::wstring wide = std::filesystem::path(std::u8string(path.begin(), path.end())).wstring();
            UINT sw = 0, sh = 0;
            if (SUCCEEDED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&factory))) &&
                SUCCEEDED(factory->CreateDecoderFromFilename(wide.c_str(), nullptr, GENERIC_READ, WICDecodeMetadataCacheOnLoad, &decoder)) &&
                SUCCEEDED(decoder->GetFrame(0, &frame)) && SUCCEEDED(frame->GetSize(&sw, &sh)) && sw && sh &&
                SUCCEEDED(factory->CreateFormatConverter(&premultiplied)) &&
                SUCCEEDED(premultiplied->Initialize(frame, GUID_WICPixelFormat32bppPRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                                    WICBitmapPaletteTypeCustom)) &&
                SUCCEEDED(factory->CreateBitmapScaler(&scaler)))
            {
                h = height > 0 && static_cast<UINT>(height) < sh ? height : static_cast<int>(sh);
                w = std::max(1, static_cast<int>(std::lround(static_cast<double>(sw) * h / sh)));
                if (SUCCEEDED(scaler->Initialize(premultiplied, static_cast<UINT>(w), static_cast<UINT>(h), WICBitmapInterpolationModeFant)) &&
                    SUCCEEDED(factory->CreateFormatConverter(&straight)) &&
                    SUCCEEDED(straight->Initialize(scaler, GUID_WICPixelFormat32bppRGBA, WICBitmapDitherTypeNone, nullptr, 0.0,
                                                   WICBitmapPaletteTypeCustom)))
                {
                    rgba.resize(static_cast<size_t>(w) * h * 4u);
                    ok = SUCCEEDED(straight->CopyPixels(nullptr, static_cast<UINT>(w) * 4u, static_cast<UINT>(rgba.size()), rgba.data()));
                }
            }
            for (IUnknown *p : {static_cast<IUnknown *>(straight), static_cast<IUnknown *>(scaler), static_cast<IUnknown *>(premultiplied),
                                static_cast<IUnknown *>(frame), static_cast<IUnknown *>(decoder), static_cast<IUnknown *>(factory)})
                if (p)
                    p->Release();
            if (SUCCEEDED(com))
                CoUninitialize();
            return ok;
#endif
        }

        Picture *pictureFor(const char *path)
        {
            for (Picture &p : g_pictures)
                if (p.rect >= 0 && p.path == path)
                    return &p;
            return nullptr;
        }

        Font *fontFor(const char *path)
        {
            for (Font &f : g_fonts)
                if (f.sizes[0] && f.path == path)
                    return &f;
            return nullptr;
        }

        unsigned int nextCodepoint(const char *&s, const char *end)
        {
            unsigned int c = 0;
            const int n = ImTextCharFromUtf8(&c, s, end);
            s += n > 0 ? n : 1;
            return c;
        }

        struct Run
        {
            ImFont *font = nullptr;
            float scale = 1.0f, scaleX = 1.0f; // the font's pixels -> ours
            float tracking = 0.0f;
        };

        float runWidth(const Run &run, const char *text, const char *end)
        {
            float width = 0.0f;
            bool first = true;
            for (const char *s = text; s < end;)
            {
                const ImFontGlyph *g = run.font->FindGlyph(static_cast<ImWchar>(nextCodepoint(s, end)));
                if (!g)
                    continue;
                width += g->AdvanceX * run.scaleX + (first ? 0.0f : run.tracking);
                first = false;
            }
            return width;
        }

        // Glyph by glyph from the atlas, so the letters can be squeezed and spaced.
        void runDraw(ImDrawList *list, const Run &run, const char *text, const char *end, float x, float top, ImU32 colour)
        {
            for (const char *s = text; s < end;)
            {
                const ImFontGlyph *g = run.font->FindGlyph(static_cast<ImWchar>(nextCodepoint(s, end)));
                if (!g)
                    continue;
                if (g->Visible)
                {
                    list->PrimReserve(6, 4);
                    list->PrimRectUV(ImVec2(x + g->X0 * run.scaleX, top + g->Y0 * run.scale),
                                     ImVec2(x + g->X1 * run.scaleX, top + g->Y1 * run.scale), ImVec2(g->U0, g->V0),
                                     ImVec2(g->U1, g->V1), colour);
                }
                x += g->AdvanceX * run.scaleX + run.tracking;
            }
        }

        template <typename Fn>
        void forStrokeOffsets(float radius, Fn fn)
        {
            const int rings = std::clamp(static_cast<int>(std::ceil(radius / 1.5f)), 1, 4);
            for (int r = 1; r <= rings; ++r)
            {
                const float rr = radius * static_cast<float>(r) / static_cast<float>(rings);
                const int n = std::clamp(static_cast<int>(std::ceil(6.2831853f * rr)), 8, 32);
                for (int i = 0; i < n; ++i)
                {
                    const float a = 6.2831853f * static_cast<float>(i) / static_cast<float>(n);
                    fn(rr * std::cos(a), rr * std::sin(a));
                }
            }
        }

        void drawText(ImDrawList *list, const screen::Item &item, const char *text, const char *fontPath, float x0, float y0,
                      float w, float h)
        {
            const float cap = item.size * h;
            Font *font = cap >= 1.0f && *text ? fontFor(fontPath) : nullptr;
            if (!font)
                return;
            const float fontSize = cap / std::max(0.05f, font->capRatio);
            // Softening: the letters from a smaller bake drawn larger (Rearmed bakes at fontSize / soften).
            const float soften = std::max(1.0f, item.blur * h);
            Run run;
            run.font = font->sizes[fontSize / soften <= kFontSizes[0] * 1.15f || !font->sizes[1] ? 0 : 1];
            run.scale = fontSize / run.font->FontSize;
            run.scaleX = run.scale * std::max(0.05f, item.scale_x);
            run.tracking = item.tracking * h;
            const char *end = text + std::strlen(text);
            float width = runWidth(run, text, end);
            if (item.max_width > 0.0f && width > item.max_width * h)
            {
                const float squeeze = item.max_width * h / width;
                run.scaleX *= squeeze;
                run.tracking *= squeeze;
                width = item.max_width * h;
            }
            const ImFontGlyph *capH = run.font->FindGlyph(static_cast<ImWchar>('H'));
            float x = item.align == screen::AlignBeforeLast ? g_lastLeft - item.x * h - width
                      : item.align == screen::AlignAfterText
                          ? g_lastTextEnd + item.x * h
                          : x0 + item.x * w - (item.align == screen::AlignCentre ? 0.5f * width : item.align == screen::AlignRight ? width : 0.0f);
            float top = y0 + item.y * h - (capH ? capH->Y1 : run.font->Ascent) * run.scale;
            if (item.blur <= 0.0f)
            {
                x = std::floor(x + 0.5f);
                top = std::floor(top + 0.5f);
            }
            if (item.shadow >> 24)
                runDraw(list, run, text, end, x + item.shadow_x * h, top + item.shadow_y * h, item.shadow);
            if ((item.stroke >> 24) && item.stroke_width > 0.0f)
                forStrokeOffsets(item.stroke_width * h, [&](float dx, float dy) { runDraw(list, run, text, end, x + dx, top + dy, item.stroke); });
            if (item.fill >> 24)
                runDraw(list, run, text, end, x, top, item.fill);
            g_lastTextEnd = x + width;
            g_lastLeft = x;
        }

        void drawTriangle(ImDrawList *list, const screen::Item &item, float x0, float y0, float w, float h)
        {
            ImVec2 p[3] = {ImVec2(x0 + item.x * w, y0 + item.y * h), ImVec2(x0 + item.x1 * w, y0 + item.y1 * h),
                           ImVec2(x0 + item.x2 * w, y0 + item.y2 * h)};
            const auto cross = [](const ImVec2 &o, const ImVec2 &a, const ImVec2 &b) { return (a.x - o.x) * (b.y - o.y) - (a.y - o.y) * (b.x - o.x); };
            if (cross(p[0], p[1], p[2]) < 0.0f) // ImGui's anti-aliased fills want clockwise points
                std::swap(p[1], p[2]);
            const auto grown = [&](float d, ImVec2 *out)
            {
                const auto length = [](const ImVec2 &a, const ImVec2 &b) { return std::sqrt((a.x - b.x) * (a.x - b.x) + (a.y - b.y) * (a.y - b.y)); };
                const float a = length(p[1], p[2]), b = length(p[2], p[0]), c = length(p[0], p[1]), perimeter = a + b + c;
                const float r = perimeter > 0.0f ? std::fabs(cross(p[0], p[1], p[2])) / perimeter : 0.0f;
                const float k = r > 0.0f ? (r + d) / r : 1.0f;
                const ImVec2 centre((a * p[0].x + b * p[1].x + c * p[2].x) / std::max(perimeter, 1e-6f),
                                    (a * p[0].y + b * p[1].y + c * p[2].y) / std::max(perimeter, 1e-6f));
                for (int i = 0; i < 3; ++i)
                    out[i] = ImVec2(centre.x + (p[i].x - centre.x) * k, centre.y + (p[i].y - centre.y) * k);
            };
            const float stroke = (item.stroke >> 24) ? item.stroke_width * h : 0.0f;
            const float fringe = list->_FringeScale;
            list->_FringeScale = std::max(1.0f, item.blur * h);
            ImVec2 outer[3];
            grown(stroke, outer);
            if (item.shadow >> 24)
            {
                const ImVec2 s(item.shadow_x * h, item.shadow_y * h);
                list->AddTriangleFilled(ImVec2(outer[0].x + s.x, outer[0].y + s.y), ImVec2(outer[1].x + s.x, outer[1].y + s.y),
                                        ImVec2(outer[2].x + s.x, outer[2].y + s.y), item.shadow);
            }
            if (stroke > 0.0f)
                list->AddTriangleFilled(outer[0], outer[1], outer[2], item.stroke);
            if (item.fill >> 24)
                list->AddTriangleFilled(p[0], p[1], p[2], item.fill);
            list->_FringeScale = fringe;
        }

        void drawRect(ImDrawList *list, const screen::Item &item, float x0, float y0, float w, float h)
        {
            const ImVec2 a(item.align == screen::AlignAfterText ? g_lastTextEnd + item.x * h : x0 + item.x * w, y0 + item.y * h),
                b(x0 + item.x1 * w, y0 + item.y1 * h);
            if (b.x <= a.x)
                return;
            const float stroke = (item.stroke >> 24) ? item.stroke_width * h : 0.0f;
            const auto box = [&](ImVec2 p, ImVec2 q, ImU32 colour)
            {
                const ImVec2 corners[4] = {p, ImVec2(q.x, p.y), q, ImVec2(p.x, q.y)};
                list->AddConvexPolyFilled(corners, 4, colour);
            };
            const float fringe = list->_FringeScale;
            if (item.blur > 0.0f)
                list->_FringeScale = std::max(1.0f, item.blur * h);
            if (item.shadow >> 24)
                box(ImVec2(a.x - stroke + item.shadow_x * h, a.y - stroke + item.shadow_y * h),
                    ImVec2(b.x + stroke + item.shadow_x * h, b.y + stroke + item.shadow_y * h), item.shadow);
            if (stroke > 0.0f)
                box(ImVec2(a.x - stroke, a.y - stroke), ImVec2(b.x + stroke, b.y + stroke), item.stroke);
            if (item.fill >> 24)
                box(a, b, item.fill);
            list->_FringeScale = fringe;
        }

        // u v of the picture (0..1) in the atlas.
        ImVec2 at(const Picture &p, float u, float v)
        {
            return ImVec2(p.uv0.x + (p.uv1.x - p.uv0.x) * u, p.uv0.y + (p.uv1.y - p.uv0.y) * v);
        }

        void image(ImDrawList *list, const Picture &p, ImVec2 a, ImVec2 b, float v0, float v1, ImU32 tint)
        {
            list->AddImage(ImGui::GetIO().Fonts->TexID, a, b, at(p, 0.0f, v0), at(p, 1.0f, v1), tint);
        }

        void drawImage(ImDrawList *list, const screen::Item &item, const char *path, float x0, float y0, float w, float h)
        {
            const bool before = item.align == screen::AlignBeforeLast, after = item.align == screen::AlignAfterText;
            const float left = after ? g_lastTextEnd + item.x * h : 0.0f;
            const float right = before ? g_lastLeft - item.x * h : after ? left + item.x1 * h : x0 + item.x1 * w;
            const ImVec2 a(before ? right - item.x1 * h : after ? left : x0 + item.x * w, y0 + item.y * h), b(right, y0 + item.y1 * h);
            g_lastLeft = a.x;
            if (after)
                g_lastTextEnd = b.x;
            const Picture *p = pictureFor(path);
            if (!p || (item.fill >> 24) == 0u || b.y - a.y < 1.0f)
                return;
            if (item.size <= 0.0f)
                return image(list, *p, a, b, 0.0f, 1.0f, item.fill);
            // Ends kept in proportion (at most half the drawn height each), the middle stretched.
            const float v = std::min(item.size, 0.5f);
            const float end = std::min(v * static_cast<float>(p->h) * (b.x - a.x) / static_cast<float>(p->w), 0.5f * (b.y - a.y));
            image(list, *p, a, ImVec2(b.x, a.y + end), 0.0f, v, item.fill);
            image(list, *p, ImVec2(a.x, a.y + end), ImVec2(b.x, b.y - end), v, 1.0f - v, item.fill);
            image(list, *p, ImVec2(a.x, b.y - end), b, 1.0f - v, 1.0f, item.fill);
        }

        void drawLine(ImDrawList *list, const screen::Item &item, const char *path, float x0, float y0, float w, float h)
        {
            const ImVec2 a(x0 + item.x * w, y0 + item.y * h), b(x0 + item.x1 * w, y0 + item.y1 * h);
            const float thickness = item.stroke_width * h, dx = b.x - a.x, dy = b.y - a.y;
            const float length = std::sqrt(dx * dx + dy * dy);
            if ((item.fill >> 24) == 0u || thickness <= 0.0f || length < 0.5f)
                return;
            if (const Picture *p = path && *path ? pictureFor(path) : nullptr)
            {
                const ImVec2 n(-dy / length * 0.5f * thickness, dx / length * 0.5f * thickness);
                const float u0 = item.x2 == 0.0f && item.y2 == 0.0f ? 0.0f : item.x2;
                const float u1 = item.x2 == 0.0f && item.y2 == 0.0f ? 1.0f : item.y2;
                list->AddImageQuad(ImGui::GetIO().Fonts->TexID, ImVec2(a.x - n.x, a.y - n.y), ImVec2(b.x - n.x, b.y - n.y),
                                   ImVec2(b.x + n.x, b.y + n.y), ImVec2(a.x + n.x, a.y + n.y), at(*p, u0, 0.0f), at(*p, u1, 0.0f),
                                   at(*p, u1, 1.0f), at(*p, u0, 1.0f), item.fill);
                return;
            }
            list->AddLine(a, b, item.fill, thickness);
        }

        void drawRounded(ImDrawList *list, const screen::Item &item, float x0, float y0, float w, float h)
        {
            const ImVec2 a(x0 + item.x * w, y0 + item.y * h), b(x0 + item.x1 * w, y0 + item.y1 * h);
            if (b.x - a.x < 1.0f || b.y - a.y < 1.0f)
                return;
            const float rounding = item.size * h;
            if (item.fill >> 24)
                list->AddRectFilled(a, b, item.fill, rounding);
            if (const float t = item.stroke_width * h; (item.stroke >> 24) && t > 0.0f)
                list->AddRect(ImVec2(a.x + 0.5f * t, a.y + 0.5f * t), ImVec2(b.x - 0.5f * t, b.y - 0.5f * t), item.stroke,
                              std::max(0.0f, rounding - 0.5f * t), t);
        }
    }

    void wantFont(const std::string &path) { g_fonts.push_back(Font{path}); }
    void wantPicture(const std::string &path, float heightShare) { g_pictures.push_back(Picture{path, heightShare}); }
    void wantRgba(const std::string &path, int w, int h, std::vector<uint8_t> rgba)
    {
        if (w <= 0 || h <= 0 || rgba.size() < static_cast<size_t>(w) * static_cast<size_t>(h) * 4u)
            return;
        for (Picture &p : g_pictures)
        {
            if (p.path == path)
            {
                p.w = w;
                p.h = h;
                p.rgba = std::move(rgba);
                p.tried = true;
                return;
            }
        }
        Picture p;
        p.path = path;
        p.w = w;
        p.h = h;
        p.rgba = std::move(rgba);
        p.tried = true;
        g_pictures.push_back(std::move(p));
    }
    void setBackdrop(const std::string &path)
    {
        g_backdrop = path;
        wantPicture(path, 1.0f);
    }

    void buildAtlas()
    {
        if (!ImGui::GetCurrentContext())
            return;
        ImGuiIO &io = ImGui::GetIO();
        if (io.Fonts->Fonts.empty())
            io.Fonts->AddFontDefault(); // the SDK menu's font stays the first
        io.Fonts->TexDesiredWidth = 4096;
        io.Fonts->TexGlyphPadding = 2;
        io.Fonts->Flags |= ImFontAtlasFlags_NoPowerOfTwoHeight;
        for (Font &f : g_fonts)
        {
            f.sizes[0] = f.sizes[1] = nullptr;
#ifdef PS2RECOMP_ANDROID
            if (f.ttf.empty() && !ps2::android_host::ReadAssetBytes(f.path.c_str(), f.ttf))
            {
                LOGW("options: font did not load: %s", f.path.c_str());
                continue;
            }
#endif
            for (int i = 0; i < 2; ++i)
            {
                ImFontConfig config;
                config.OversampleH = 2; // the letters are squeezed sideways
                config.OversampleV = 1;
#ifdef PS2RECOMP_ANDROID
                config.FontDataOwnedByAtlas = false;
                f.sizes[i] = io.Fonts->AddFontFromMemoryTTF(f.ttf.data(), static_cast<int>(f.ttf.size()), kFontSizes[i], &config);
#else
                f.sizes[i] = io.Fonts->AddFontFromFileTTF(f.path.c_str(), kFontSizes[i], &config);
#endif
                if (!f.sizes[i])
                {
                    LOGW("options: font did not load: %s", f.path.c_str());
                    break;
                }
            }
        }
#ifdef PS2RECOMP_ANDROID
        const app::Mode mode = app::WindowSize();
        const uint32_t shortSide = std::min(mode.width, mode.height);
        // Clamp to 1080p so the 32:9 backdrop (at most 3840x1080) always fits inside the 4096-wide atlas.
        const int screen = static_cast<int>(std::clamp(shortSide ? shortSide : 720u, 480u, 1080u));
#else
        const int screen = std::max(480, GetSystemMetrics(SM_CYSCREEN));
#endif
        for (Picture &p : g_pictures)
        {
            if (!p.tried)
            {
                p.tried = true;
                if (!decode(p.path, static_cast<int>(std::ceil(p.share * screen)), p.rgba, p.w, p.h))
                    LOGW("options: picture did not load: %s", p.path.c_str());
            }
            p.rect = p.rgba.empty() ? -1 : io.Fonts->AddCustomRectRegular(p.w, p.h);
        }
        if (!io.Fonts->Build())
        {
            LOGW("options: the font atlas did not build");
            return;
        }
        unsigned char *pixels = nullptr;
        int tw = 0, th = 0;
        io.Fonts->GetTexDataAsRGBA32(&pixels, &tw, &th); // the renderer uploads this buffer, ours written in
        for (Picture &p : g_pictures)
        {
            if (p.rect < 0)
                continue;
            const ImFontAtlasCustomRect *r = io.Fonts->GetCustomRectByIndex(p.rect);
            for (int y = 0; y < p.h; ++y)
                std::memcpy(pixels + (static_cast<size_t>(r->Y + y) * tw + r->X) * 4u, p.rgba.data() + static_cast<size_t>(y) * p.w * 4u,
                            static_cast<size_t>(p.w) * 4u);
            io.Fonts->CalcCustomRectUV(r, &p.uv0, &p.uv1);
#ifdef PS2RECOMP_ANDROID
            p.rgba.clear();
            p.rgba.shrink_to_fit();
#endif
        }
        for (Font &f : g_fonts)
            if (f.sizes[1])
                if (const ImFontGlyph *g = f.sizes[1]->FindGlyph(static_cast<ImWchar>('H')); g && g->Y1 > g->Y0)
                    f.capRatio = (g->Y1 - g->Y0) / f.sizes[1]->FontSize;
        LOGR("options: atlas %dx%d, %zu fonts, %zu pictures", tw, th, g_fonts.size(), g_pictures.size());
    }

    void set(const std::vector<screen::Item> &items, const std::string &strings, float wallAlpha, float wallBright)
    {
        std::lock_guard lock(g_lock);
        g_items = items;
        g_strings = strings;
        g_wallAlpha = wallAlpha;
        g_wallBright = wallBright;
        g_stale = 0;
        g_active.store(!g_items.empty() || g_wallAlpha > 0.0f, std::memory_order_release);
    }

    void clear()
    {
        std::lock_guard lock(g_lock);
        g_items.clear();
        g_strings.clear();
        g_wallAlpha = 0.0f;
        g_active.store(false, std::memory_order_release);
    }

    bool active() { return g_active.load(std::memory_order_acquire); }

    void draw()
    {
        std::lock_guard lock(g_lock);
        if (g_items.empty() && g_wallAlpha <= 0.0f)
            return;
        if (++g_stale > kStaleLimit)
        {
            g_items.clear();
            g_wallAlpha = 0.0f;
            g_active.store(false, std::memory_order_release);
            return;
        }
        const ImVec2 size = ImGui::GetIO().DisplaySize;
        const float w = size.x, h = size.y;
        if (w <= 1.0f || h <= 1.0f)
            return;
        ImDrawList *list = ImGui::GetBackgroundDrawList();
        list->PushClipRect(ImVec2(0.0f, 0.0f), size, true);
        if (const Picture *wall = g_backdrop.empty() ? nullptr : pictureFor(g_backdrop.c_str()); wall && g_wallAlpha > 0.0f)
        {
            // The middle of the wall at the window's shape (it is 32:9: any screen up to that is filled).
            const float pictureAspect = static_cast<float>(wall->w) / static_cast<float>(wall->h), aspect = w / h;
            const float su = std::min(1.0f, aspect / pictureAspect), sv = std::min(1.0f, pictureAspect / aspect);
            const int c = static_cast<int>(std::lround(255.0f * std::clamp(g_wallBright, 0.0f, 1.0f)));
            const int a = static_cast<int>(std::lround(255.0f * std::clamp(g_wallAlpha, 0.0f, 1.0f)));
            list->AddImage(ImGui::GetIO().Fonts->TexID, ImVec2(0.0f, 0.0f), size, at(*wall, 0.5f - 0.5f * su, 0.5f - 0.5f * sv),
                           at(*wall, 0.5f + 0.5f * su, 0.5f + 0.5f * sv), IM_COL32(c, c, c, a));
        }
        const auto str = [&](uint32_t offset) { return offset < g_strings.size() ? g_strings.c_str() + offset : ""; };
        for (const screen::Item &item : g_items)
        {
            switch (item.kind)
            {
            case screen::Text:
                drawText(list, item, str(item.text), str(item.font), 0.0f, 0.0f, w, h);
                break;
            case screen::Triangle:
                drawTriangle(list, item, 0.0f, 0.0f, w, h);
                break;
            case screen::Rect:
                drawRect(list, item, 0.0f, 0.0f, w, h);
                break;
            case screen::Image:
                drawImage(list, item, str(item.text), 0.0f, 0.0f, w, h);
                break;
            case screen::Line:
                drawLine(list, item, str(item.text), 0.0f, 0.0f, w, h);
                break;
            case screen::Rounded:
                drawRounded(list, item, 0.0f, 0.0f, w, h);
                break;
            }
        }
        list->PopClipRect();
    }
}
