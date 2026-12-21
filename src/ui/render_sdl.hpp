// SPDX-License-Identifier: MIT
// RmlUi render interface over an SDL_Renderer (any SDL renderer: Direct3D 11 on a normal PC, software for snapshots
// and for machines without a usable GPU). Adapted from RmlUi's own SDL renderer backend (MIT, Michael R. P. Ragazzon
// and contributors, RmlUi 6.3): textures load through SDL's built-in PNG reader instead of SDL_image, and the frame is
// not cleared here (the window draws the header art first).
//
// No clip masks, transforms, filters or shaders: the stylesheet therefore uses only flat colours, borders, rounded
// corners and images, which is all this renderer draws.
#pragma once

#include <RmlUi/Core/RenderInterface.h>
#include <SDL3/SDL.h>

#include <filesystem>
#include <memory>

namespace desmm::ui {

class SdlRenderInterface final : public Rml::RenderInterface {
public:
    explicit SdlRenderInterface(SDL_Renderer* renderer);

    /// Pictures of Nexus mods: a texture whose name holds "nxthumb-<file name>" is that file in `dir` (JPEG or PNG).
    void set_thumb_dir(std::filesystem::path dir) { thumb_dir_ = std::move(dir); }

    /// The interface kit: a texture whose path holds "/kit/<name>" is <name> in `dir` (built from the player's game or drawn by us).
    void set_kit_dir(std::filesystem::path dir) { kit_dir_ = std::move(dir); }

    void begin_frame();   ///< sets the blend mode (premultiplied alpha, as RmlUi serves it)

    Rml::CompiledGeometryHandle CompileGeometry(Rml::Span<const Rml::Vertex> vertices, Rml::Span<const int> indices) override;
    void ReleaseGeometry(Rml::CompiledGeometryHandle geometry) override;
    void RenderGeometry(Rml::CompiledGeometryHandle handle, Rml::Vector2f translation, Rml::TextureHandle texture) override;
    Rml::TextureHandle LoadTexture(Rml::Vector2i& texture_dimensions, const Rml::String& source) override;
    Rml::TextureHandle GenerateTexture(Rml::Span<const Rml::byte> source, Rml::Vector2i source_dimensions) override;
    void ReleaseTexture(Rml::TextureHandle texture_handle) override;
    void EnableScissorRegion(bool enable) override;
    void SetScissorRegion(Rml::Rectanglei region) override;

private:
    struct GeometryView {
        Rml::Span<const Rml::Vertex> vertices;
        Rml::Span<const int> indices;
    };
    SDL_Renderer* renderer_;
    std::filesystem::path thumb_dir_;
    std::filesystem::path kit_dir_;
    SDL_Rect scissor_{};
    bool scissor_on_ = false;
    std::unique_ptr<SDL_Vertex[]> verts_;
    size_t verts_size_ = 0;
};

}  // namespace desmm::ui
