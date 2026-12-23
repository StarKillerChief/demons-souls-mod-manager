// SPDX-License-Identifier: MIT
// See render_sdl.hpp. Derived from RmlUi's RmlUi_Renderer_SDL.cpp (MIT).
#include "ui/render_sdl.hpp"

#include "ui/image_decode.hpp"

#include <RmlUi/Core/Core.h>
#include <RmlUi/Core/FileInterface.h>

#include <algorithm>
#include <vector>

namespace desmm::ui {

SdlRenderInterface::SdlRenderInterface(SDL_Renderer* renderer) : renderer_(renderer) {}

void SdlRenderInterface::begin_frame() {
    SDL_SetRenderViewport(renderer_, nullptr);
    SDL_SetRenderClipRect(renderer_, nullptr);
    SDL_SetRenderDrawBlendMode(renderer_, SDL_BLENDMODE_BLEND);
    scissor_on_ = false;
}

Rml::CompiledGeometryHandle SdlRenderInterface::CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) {
    return reinterpret_cast<Rml::CompiledGeometryHandle>(new GeometryView{vertices, indices});
}

void SdlRenderInterface::ReleaseGeometry(Rml::CompiledGeometryHandle geometry) { delete reinterpret_cast<GeometryView*>(geometry); }

void SdlRenderInterface::RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) {
    const GeometryView* g = reinterpret_cast<GeometryView*>(handle);
    const size_t nv = g->vertices.size();
    if (verts_size_ < nv) {
        verts_size_ = nv + nv / 2;
        verts_.reset(new SDL_Vertex[verts_size_]);
    }
    for (size_t i = 0; i < nv; ++i) {
        const Rml::Vertex& v = g->vertices[i];
        SDL_Vertex& o = verts_[i];
        o.position = {v.position.x + translation.x, v.position.y + translation.y};
        o.tex_coord = {v.tex_coord.x, v.tex_coord.y};
        // RmlUi serves premultiplied colours; SDL's plain blend mode (the one every SDL renderer supports, software
        // included) wants straight alpha, so undo the multiplication.
        const float a = v.colour.alpha / 255.f;
        const float k = a > 0.f ? 1.f / a : 0.f;
        o.color = {std::min(1.f, v.colour.red / 255.f * k), std::min(1.f, v.colour.green / 255.f * k), std::min(1.f, v.colour.blue / 255.f * k), a};
    }
    SDL_RenderGeometry(renderer_, reinterpret_cast<SDL_Texture*>(texture), verts_.get(), int(nv), g->indices.data(), int(g->indices.size()));
}

Rml::TextureHandle SdlRenderInterface::LoadTexture(Rml::Vector2i& dims, const Rml::String& source) {
    if (const size_t at = source.find("nxthumb-"); at != Rml::String::npos) {   // a picture of a Nexus mod, by its cached name
        const std::string name = source.substr(at + 8);
        if (thumb_dir_.empty() || name.empty() || name.find_first_of("/\\:") != std::string::npos || name.find("..") != std::string::npos) return {};
        DecodedImage img;
        if (!decode_image_file(thumb_dir_ / std::filesystem::u8path(name), img)) return {};
        SDL_Surface* s = SDL_CreateSurfaceFrom(img.w, img.h, SDL_PIXELFORMAT_RGBA32, img.rgba.data(), img.w * 4);
        if (!s) return {};
        dims = {img.w, img.h};
        SDL_Texture* t = SDL_CreateTextureFromSurface(renderer_, s);
        SDL_DestroySurface(s);
        if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
        return reinterpret_cast<Rml::TextureHandle>(t);
    }
    // the paths come in the system's code page; SDL takes UTF-8 (a folder with accents, such as a user name, broke the icons)
    std::filesystem::path path = std::filesystem::path(source);
    if (const size_t k = source.rfind("/kit/"); k != std::string::npos) {   // a piece of the interface kit, by name
        const std::string name = source.substr(k + 5);
        if (kit_dir_.empty() || name.empty() || name.find_first_of("/\\:") != std::string::npos || name.find("..") != std::string::npos) return {};
        path = kit_dir_ / std::filesystem::u8path(name);
    }
    const auto utf8 = path.u8string();
    SDL_Surface* png = SDL_LoadPNG(reinterpret_cast<const char*>(utf8.c_str()));
    if (!png) return {};
    SDL_Surface* rgba = SDL_ConvertSurface(png, SDL_PIXELFORMAT_RGBA32);
    SDL_DestroySurface(png);
    if (!rgba) return {};
    dims = {rgba->w, rgba->h};
    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer_, rgba);
    SDL_DestroySurface(rgba);
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return reinterpret_cast<Rml::TextureHandle>(t);
}

Rml::TextureHandle SdlRenderInterface::GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i dims) {
    // RmlUi hands over premultiplied pixels; keep a straight-alpha copy for SDL's plain blend mode.
    std::vector<Rml::byte> straight(source.begin(), source.end());
    for (size_t i = 0; i + 3 < straight.size(); i += 4) {
        const int a = straight[i + 3];
        if (a > 0 && a < 255)
            for (int c = 0; c < 3; ++c) straight[i + size_t(c)] = Rml::byte(std::min(255, int(straight[i + size_t(c)]) * 255 / a));
    }
    SDL_Surface* s = SDL_CreateSurfaceFrom(dims.x, dims.y, SDL_PIXELFORMAT_RGBA32, straight.data(), dims.x * 4);
    if (!s) return {};
    SDL_Texture* t = SDL_CreateTextureFromSurface(renderer_, s);
    SDL_DestroySurface(s);
    if (t) SDL_SetTextureBlendMode(t, SDL_BLENDMODE_BLEND);
    return reinterpret_cast<Rml::TextureHandle>(t);
}

void SdlRenderInterface::ReleaseTexture(Rml::TextureHandle t) { SDL_DestroyTexture(reinterpret_cast<SDL_Texture*>(t)); }

void SdlRenderInterface::EnableScissorRegion(bool enable) {
    scissor_on_ = enable;
    SDL_SetRenderClipRect(renderer_, enable ? &scissor_ : nullptr);
}

void SdlRenderInterface::SetScissorRegion(Rml::Rectanglei r) {
    scissor_ = {r.Left(), r.Top(), r.Width(), r.Height()};
    if (scissor_on_) SDL_SetRenderClipRect(renderer_, &scissor_);
}

}  // namespace desmm::ui
