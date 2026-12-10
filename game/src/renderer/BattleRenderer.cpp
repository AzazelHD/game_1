#include "engine/math/Vec2.h"
#include "engine/core/App.h"
#include "engine/renderer/Color.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/FontManager.h"
#include "engine/renderer/Renderer.h"
#include "engine/renderer/DebugRenderer.h"
#include "engine/renderer/Camera.h"
#include "config/GameConstants.h"
#include "renderer/BattleRenderer.h"
#include "renderer/BattleWorldProjection.h"
#include "battle/map/BattleMap.h"
#include "battle/combat/SkillEffects.h"
#include "battle/unit/Unit.h"
#include "ui/Cursor.h"
#include "ui/UnitPortrait.h"

#include <algorithm>
#include <cmath>

namespace
{
    // Spawn-overlay colours.
    constexpr FColor COL_PLAYER_SPAWN = {0.18f, 0.52f, 0.89f, 0.55f}; // blue
    constexpr FColor COL_ENEMY_SPAWN = {0.89f, 0.18f, 0.18f, 0.55f};  // red

    // Cursor colours.
    constexpr FColor COL_BLACK = {0.0f, 0.0f, 0.0f, 1.0f};
    constexpr FColor COL_RED = {1.0f, 0.0f, 0.0f, 1.0f};

    // Facing dial colours — the active dot is yellow so the choose-facing
    // indicator reads clearly against the unit tints; the alternatives are
    // dimmed gray.
    constexpr Color COL_FACING_ACTIVE = {255, 210, 40, 255}; // yellow
    constexpr Color COL_FACING_DIM = {120, 120, 120, 150};   // gray

    // Screen-space unit direction for a given iso facing (2:1 tiles) — the
    // four dial dots sit on these diagonals.
    Vec2f facingScreenDir(IsoDirection facing)
    {
        switch (facing)
        {
        case IsoDirection::SouthEast: return Vec2f{1.0f, 0.5f};
        case IsoDirection::SouthWest: return Vec2f{-1.0f, 0.5f};
        case IsoDirection::NorthEast: return Vec2f{1.0f, -0.5f};
        case IsoDirection::NorthWest: return Vec2f{-1.0f, -0.5f};
        }
        return Vec2f{};
    }

    // Fills a small disc — the renderer's smooth fan-based primitive keeps the
    // rim round even at the dial's 2-4 px dot size.
    void drawDot(Renderer *renderer, Vec2f center, float radius, Color color)
    {
        if (!renderer)
            return;
        renderer->setBlendMode(Renderer::BlendMode::Blend);
        renderer->setDrawColor(color);
        renderer->fillCircle(center, radius);
    }

    // The choose-facing indicator (Tactics-Ogre/FFTA style): four small dots
    // above the head, laid out on the isometric diagonals. The dot matching
    // `facing` is a solid yellow; the other three are dimmed gray. Drawn
    // ONLY while a facing choice is active — never on idle/placed units.
    // `headCenter` is the sprite's centre (top edge of the head) and
    // `spacing` is the dial radius in pixels.
    void drawFacingDial(Renderer *renderer, Vec2f headCenter, IsoDirection facing, float spacing)
    {
        if (!renderer)
            return;

        const float activeR = spacing * 0.30f;
        const float dimR = spacing * 0.20f;
        const IsoDirection dirs[4] = {IsoDirection::NorthEast, IsoDirection::SouthEast,
                                      IsoDirection::SouthWest, IsoDirection::NorthWest};
        for (const IsoDirection d : dirs)
        {
            const Vec2f pos = headCenter + facingScreenDir(d) * spacing;
            drawDot(renderer, pos, (d == facing) ? activeR : dimR,
                    (d == facing) ? COL_FACING_ACTIVE : COL_FACING_DIM);
        }
    }
}

BattleRenderer::BattleRenderer(Renderer *renderer)
    : m_renderer(renderer)
{
}

std::optional<BattleRenderer::StatusIndicator> BattleRenderer::statusIndicator(const Unit &unit, double elapsed, bool acting)
{
    const auto &statuses = unit.getStatuses();
    const auto &mods = unit.getStatMods();
    const std::size_t count = statuses.size() + mods.size();
    if (acting || unit.isDead() || count == 0)
        return std::nullopt;

    constexpr double visibleSeconds = 1.0;
    constexpr double slotSeconds = 1.5;
    const double cycleTime = std::fmod(std::max(elapsed, 0.0), slotSeconds * static_cast<double>(count));
    if (std::fmod(cycleTime, slotSeconds) >= visibleSeconds)
        return std::nullopt;
    const auto index = static_cast<std::size_t>(cycleTime / slotSeconds);
    if (index < statuses.size())
    {
        const StatusInfo &info = statusInfo(statuses[index].type);
        return StatusIndicator{info.label[0], info.harmful};
    }
    const TemporaryStatMod &mod = mods[index - statuses.size()];
    return StatusIndicator{skill_effects::statKindLabel(mod.stat)[0], mod.amount < 0};
}

void BattleRenderer::drawScene(const BattleRendererContext &ctx) const
{
    if (!m_renderer || !ctx.tileset || ctx.mapData.isEmpty())
        return;

    const float s = static_cast<float>(ctx.scale) * ctx.camera.getZoom();
    const Vec2f viewport = ctx.camera.getViewportSize();
    const float halfTW = static_cast<float>(ctx.mapData.tileWidth) * s * 0.5f;
    const float halfTH = static_cast<float>(ctx.mapData.tileHeight) * s * 0.5f;
    const auto tileLayers = collectTileLayers(ctx);
    const auto spawnGrid = buildSpawnGrid(ctx);
    const auto unitRender = buildUnitRenderList(ctx.units);

    m_renderer->setBlendMode(Renderer::BlendMode::Blend);

    for (int row = 0; row < ctx.mapData.height; ++row)
    {
        for (int col = 0; col < ctx.mapData.width; ++col)
        {
            const Vec2f screenPos = ctx.camera.tileToScreen(Vec2i{col, row});
            const float ax = screenPos.x;
            const float ay = screenPos.y;

            const float spriteSh = ctx.spriteH * s;
            const float cullL = ax - 2.0f * halfTW;
            const float cullR = ax + 2.0f * halfTW;
            const float cullT = ay - 2.0f * spriteSh;
            const float cullB = ay + 2.0f * spriteSh;
            if (cullR < 0.0f || cullL > viewport.x ||
                cullB < 0.0f || cullT > viewport.y)
                continue;

            drawTileLayersAt(row, col, ax, ay, s, halfTW, halfTH,
                             tileLayers,
                             ctx.tileset, ctx.tilesPerRow, ctx.spriteH,
                             static_cast<float>(ctx.mapData.tileWidth),
                             viewport);

            if (ctx.showSpawnOverlays)
            {
                drawSpawnOverlayAt(row, col, ax, ay, s, halfTW, halfTH,
                                   spawnGrid, spawnGrid.size(),
                                   ctx.mapData.width, ctx.battleMap);
            }

            if (ctx.overlayTiles && ctx.overlayTiles->count({col, row}))
            {
                Color overlayColor = Color{255, 50, 50, 120};
                if (ctx.overlayMode == BattleOverlayMode::MoveRange)
                    overlayColor = Color{0, 100, 255, 120};
                else if (ctx.overlayMode == BattleOverlayMode::ConfirmTargets)
                    overlayColor = Color{255, 210, 80, 150};
                drawRangeOverlayAt(row, col, ax, ay, s, halfTW, halfTH,
                                   ctx.battleMap, overlayColor);
            }

            if (!ctx.hideCursor)
                drawCursorAt(row, col, ax, ay, s, halfTW, halfTH,
                             ctx.cursor, ctx.battleMap,
                             ctx.cursorHoverOffset * s, ctx.cursorTriW, ctx.cursorTriH);

            drawUnitAt(row, col, ax, ay, s, halfTW, halfTH,
                       unitRender,
                       ctx.battleMap,
                       ctx.debugRenderer,
                       ctx.movementAnimation,
                       ctx.facingChoiceUnit);

            if (ctx.facingChoiceUnit)
            {
                drawFacingPickerAt(row, col, ax, ay, s, halfTW, halfTH,
                                   unitRender, ctx.battleMap, ctx.facingChoiceUnit,
                                   ctx.facingChoiceSelection);
            }

            if (ctx.movementAnimation && ctx.movementAnimation->isAnimating())
            {
                const Vec2f visualTile = ctx.movementAnimation->getVisualTilePos();
                const int animCol = static_cast<int>(std::floor(visualTile.x + 0.5f));
                const int animRow = static_cast<int>(std::floor(visualTile.y + 0.5f));
                if (animCol == col && animRow == row)
                    drawAnimatingUnit(ctx, s, halfTW, halfTH, unitRender);
            }
        }
    }
    drawStatusIndicators(ctx, s, halfTW, halfTH);
}

void BattleRenderer::drawStatusIndicators(const BattleRendererContext &ctx, float s, float halfTW, float halfTH) const
{
    const Font *font = FontManager::instance().get(FontRole::Body);
    if (!font)
        return;

    for (const Unit *unit : ctx.units)
    {
        if (!unit)
            continue;
        const auto indicator = statusIndicator(*unit, ctx.statusIndicatorTime, unit == ctx.actingUnit);
        if (!indicator)
            continue;

        Vec2f tile{static_cast<float>(unit->getPosition().x), static_cast<float>(unit->getPosition().y)};
        float height = ctx.battleMap.isValid(unit->getPosition().x, unit->getPosition().y)
                           ? static_cast<float>(ctx.battleMap.at(unit->getPosition().x, unit->getPosition().y).height)
                           : 0.0f;
        if (ctx.movementAnimation && ctx.movementAnimation->animatingUnit() == unit)
        {
            tile = ctx.movementAnimation->getVisualTilePos();
            height = ctx.movementAnimation->getVisualHeight();
        }
        const Vec2f anchor = ctx.camera.tileToScreen(tile);
        const std::string letter(1, indicator->letter);
        const Vec2f textSize = m_renderer->measureText(font, letter);
        const float bubbleRadius = std::max(textSize.x, textSize.y) * 0.5f + 3.0f * s;
        const Vec2f bubble{anchor.x, anchor.y - height * halfTH - halfTH - battleworld::kUnitFloatOffset * s -
                                         halfTW * 0.6f - bubbleRadius - 4.0f * s};
        m_renderer->setBlendMode(Renderer::BlendMode::Blend);
        m_renderer->setDrawColor(Color{35, 35, 45, 255});
        m_renderer->fillCircle(bubble, bubbleRadius + s);
        m_renderer->setDrawColor(Color{250, 250, 245, 255});
        m_renderer->fillCircle(bubble, bubbleRadius);
        const Color color = indicator->harmful ? Color{175, 35, 55, 255} : Color{35, 90, 175, 255};
        m_renderer->renderText(font, letter, Vec2f{bubble.x - textSize.x * 0.5f, bubble.y - textSize.y * 0.5f},
                               color, true, false, false);
    }
}

void BattleRenderer::drawBackground(FColor top, FColor bottom, Vec2f size) const
{
    const std::vector<Renderer::Vertex> verts = {
        {{0.0f, 0.0f}, top},
        {{size.x, 0.0f}, top},
        {{size.x, size.y}, bottom},
        {{0.0f, size.y}, bottom}};
    const std::vector<int> indices = {0, 1, 2, 0, 2, 3};
    m_renderer->drawGeometry(verts, indices);
}

std::vector<TileLayerRef> BattleRenderer::collectTileLayers(const BattleRendererContext &ctx) const
{
    std::vector<TileLayerRef> out;
    out.reserve(ctx.mapData.layers.size());

    for (const auto &layer : ctx.mapData.layers)
    {
        if (layer.type != LayerType::Tile || layer.tiles.empty())
            continue;

        const std::size_t expected =
            static_cast<std::size_t>(layer.width) *
            static_cast<std::size_t>(layer.height);

        if (layer.tiles.size() < expected)
            continue;

        out.push_back({&layer, layer.opacity, layer.offsetX, layer.offsetY});
    }

    return out;
}

std::vector<std::uint8_t> BattleRenderer::buildSpawnGrid(const BattleRendererContext &ctx) const
{
    const std::size_t gridSize =
        static_cast<std::size_t>(ctx.mapData.width) *
        static_cast<std::size_t>(ctx.mapData.height);

    std::vector<std::uint8_t> grid(gridSize, 0u);

    for (const GameTile *t : ctx.battleMap.playerSpawns)
    {
        const std::size_t idx =
            static_cast<std::size_t>(t->row * ctx.mapData.width + t->col);
        if (idx < gridSize)
            grid[idx] = 1u;
    }

    for (const GameTile *t : ctx.battleMap.allySpawns)
    {
        const std::size_t idx =
            static_cast<std::size_t>(t->row * ctx.mapData.width + t->col);
        if (idx < gridSize)
            grid[idx] = 2u;
    }

    for (const auto &pair : ctx.battleMap.enemySpawnsByTeam)
    {
        for (const GameTile *t : pair.second)
        {
            const std::size_t idx =
                static_cast<std::size_t>(t->row * ctx.mapData.width + t->col);
            if (idx < gridSize)
                grid[idx] = 3u;
        }
    }

    return grid;
}

std::vector<UnitRenderProxy> BattleRenderer::buildUnitRenderList(const std::vector<Unit *> &units) const
{
    std::vector<UnitRenderProxy> out;
    out.reserve(units.size());

    for (const Unit *u : units)
    {
        if (!u)
            continue;
        const std::string &name = u->getName();
        const std::string label = name.empty() ? std::string() : std::string(1, name[0]);
        out.push_back({u, u->getPosition(), u->getTeam(), !u->isDead(), label});
    }

    return out;
}

void BattleRenderer::drawUnitAt(int row, int col, float ax, float ay,
                                float s, float halfTW, float halfTH,
                                const std::vector<UnitRenderProxy> &units,
                                const BattleMap &battleMap,
                                DebugRenderer *debugRenderer,
                                const MovementAnimationController *movementAnimation,
                                const Unit *facingChoiceUnit) const
{
    if (!debugRenderer)
        return;

    const Unit *animatingUnit = (movementAnimation && movementAnimation->isAnimating())
                                    ? movementAnimation->animatingUnit()
                                    : nullptr;

    const UnitRenderProxy *unit = nullptr;

    for (const auto &u : units)
    {
        if (!u.alive)
            continue;
        // The animating unit is skipped at its LOGICAL tile — it's drawn
        // once, separately, at its interpolated position below instead.
        if (u.unit == animatingUnit)
            continue;
        if (u.pos.x == col && u.pos.y == row)
        {
            unit = &u;
            break;
        }
    }

    if (!unit)
        return;

    const GameTile &gt = battleMap.at(col, row);

    const float elev = static_cast<float>(gt.height) * halfTH;
    const float floatOffset = battleworld::kUnitFloatOffset * s;
    const float cx = ax;
    const float cy = ay - elev - halfTH - floatOffset;
    float radius = halfTW * 0.6f;

    UnitPortrait::drawPlaceholderSprite(m_renderer, FontManager::instance().get(FontRole::Body), Vec2f{cx, cy}, radius * 2.0f, unit->team, unit->debugLabel);
}

void BattleRenderer::drawAnimatingUnit(const BattleRendererContext &ctx,
                                       float s, float halfTW, float halfTH,
                                       const std::vector<UnitRenderProxy> &units) const
{
    if (!ctx.debugRenderer || !ctx.movementAnimation || !ctx.movementAnimation->isAnimating())
        return;

    const Unit *animatingUnit = ctx.movementAnimation->animatingUnit();
    const UnitRenderProxy *proxy = nullptr;
    for (const auto &u : units)
    {
        if (u.unit == animatingUnit)
        {
            proxy = &u;
            break;
        }
    }
    if (!proxy)
        return;

    const Vec2f visualTile = ctx.movementAnimation->getVisualTilePos();
    const Vec2f screenPos = ctx.camera.tileToScreen(visualTile);
    const float ax = screenPos.x;
    const float ay = screenPos.y;

    const float elev = ctx.movementAnimation->getVisualHeight() * halfTH;

    const float floatOffset = battleworld::kUnitFloatOffset * s;
    const float cx = ax;
    const float cy = ay - elev - halfTH - floatOffset;
    const float radius = halfTW * 0.6f;

    // TODO: swap placeholder circle for a real walk-cycle/jump sprite once
    // art exists — pick facing/frame from the segment's direction of travel,
    // and a distinct airborne pose for a gap jump's moving portion.
    UnitPortrait::drawPlaceholderSprite(m_renderer, FontManager::instance().get(FontRole::Body),
                                        Vec2f{cx, cy}, radius * 2.0f, proxy->team,
                                        proxy->debugLabel);
}

void BattleRenderer::drawFacingPickerAt(int row, int col, float ax, float ay,
                                        float s, float halfTW, float halfTH,
                                        const std::vector<UnitRenderProxy> &units,
                                        const BattleMap &battleMap,
                                        const Unit *facingChoiceUnit,
                                        IsoDirection selection) const
{
    const UnitRenderProxy *unit = nullptr;
    for (const auto &u : units)
    {
        if (!u.alive)
            continue;
        if (u.pos.x == col && u.pos.y == row)
        {
            unit = &u;
            break;
        }
    }
    if (!unit)
        return;

    // Only the unit actually choosing a facing gets the indicator — never
    // another unit that happens to occupy a different tile on the map.
    if (unit->unit != facingChoiceUnit)
        return;

    const GameTile &gt = battleMap.at(col, row);
    const float elev = static_cast<float>(gt.height) * halfTH;
    const float floatOffset = battleworld::kUnitFloatOffset * s;
    const float cy = ay - elev - halfTH - floatOffset;
    const float radius = halfTW * 0.6f;

    // The same iso dial as the resting indicator, but the highlighted dot
    // follows the currently selected direction. The unit's own dial is
    // suppressed while it is choosing.
    drawFacingDial(m_renderer, Vec2f{ax, cy - radius}, selection, radius * 0.45f);
}

// ── Cursor rendering (using passed parameters) ──────────────────────────────

void BattleRenderer::drawCursorAt(int row, int col, float ax, float ay,
                                  float s, float halfTW, float halfTH,
                                  const Cursor &cursor,
                                  const BattleMap &battleMap,
                                  float hoverOffset,
                                  float triW, float triH) const
{
    const Vec2i pos = cursor.getPosition();
    if (pos.x != col || pos.y != row)
        return;

    const GameTile &gt = battleMap.at(col, row);
    const float elev = static_cast<float>(gt.height) * halfTH;
    const float cx = ax;
    const float cy = ay - elev - halfTH - hoverOffset;

    drawCursorTriangle(cx, cy, s, triW, triH);
    drawCursorTicks(ax, ay, gt.height, s, halfTW, halfTH);
}

void BattleRenderer::drawCursorTriangle(float cx, float cy,
                                        float s,
                                        float triW, float triH) const
{
    const float tw = triW * s;
    const float th = triH * s;
    const float border = 2.0f;
    const std::vector<int> indices = {0, 1, 2};

    const std::vector<Renderer::Vertex> borderVerts = {
        {{cx, cy + th + border}, COL_BLACK},
        {{cx - tw - border, cy - border}, COL_BLACK},
        {{cx + tw + border, cy - border}, COL_BLACK}};
    m_renderer->drawGeometry(borderVerts, indices);

    const std::vector<Renderer::Vertex> fillVerts = {
        {{cx, cy + th}, COL_RED},
        {{cx - tw, cy}, COL_RED},
        {{cx + tw, cy}, COL_RED}};
    m_renderer->drawGeometry(fillVerts, indices);
}

void BattleRenderer::drawCursorTicks(float ax, float ay, int tileHeight,
                                     float s, float halfTW, float halfTH) const
{
    const float elev = static_cast<float>(tileHeight) * halfTH;
    const float tickLen = 4.0f * s;

    const Vec2f corners[4] = {
        {ax, ay - halfTH - elev},
        {ax + halfTW, ay - elev},
        {ax, ay + halfTH - elev},
        {ax - halfTW, ay - elev}};
    const Vec2f inward[4] = {
        {0.0f, 1.0f},  // top    → down
        {-1.0f, 0.0f}, // right  → left
        {0.0f, -1.0f}, // bottom → up
        {1.0f, 0.0f}   // left   → right
    };

    m_renderer->setDrawColor(Color{255, 255, 255, 255});
    for (int i = 0; i < 4; ++i)
    {
        m_renderer->drawLine(corners[i],
                             Vec2f{corners[i].x + inward[i].x * tickLen,
                                   corners[i].y + inward[i].y * tickLen});
    }
}

void BattleRenderer::drawTileLayersAt(int row, int col,
                                      float ax, float ay,
                                      float s, float halfTW, float halfTH,
                                      const std::vector<TileLayerRef> &layers,
                                      Texture *tileset,
                                      int tilesPerRow,
                                      float spriteH,
                                      float tileW,
                                      Vec2f viewport) const
{
    for (const auto &ref : layers)
    {
        const auto gid = ref.layer->tiles[static_cast<std::size_t>(row * ref.layer->width + col)];
        if (gid == 0)
            continue;

        const int localId = static_cast<int>(gid) - 1;
        const int srcCol = localId % tilesPerRow;
        const int srcRow = localId / tilesPerRow;

        const Recti src = {
            static_cast<int>(static_cast<float>(srcCol) * tileW),
            static_cast<int>(static_cast<float>(srcRow) * spriteH),
            static_cast<int>(tileW),
            static_cast<int>(spriteH)};
        const Rectf dst = {
            ax - halfTW + ref.offsetX * s,
            ay - spriteH * s + 2.0f * halfTH + ref.offsetY * s,
            2.0f * halfTW,
            spriteH * s};

        if (dst.x + dst.w < 0.0f || dst.x > viewport.x ||
            dst.y + dst.h < 0.0f || dst.y > viewport.y)
            continue;

        m_renderer->setTextureAlphaMod(tileset, ref.opacity);
        m_renderer->drawTexture(tileset, src, dst);
    }
}

void BattleRenderer::drawSpawnOverlayAt(int row, int col,
                                        float ax, float ay,
                                        float s, float halfTW, float halfTH,
                                        const std::vector<std::uint8_t> &spawnGrid,
                                        std::size_t gridSize,
                                        int mapWidth,
                                        const BattleMap &battleMap) const
{
    const std::size_t idx =
        static_cast<std::size_t>(row * mapWidth + col);

    if (idx >= gridSize || idx >= spawnGrid.size() || spawnGrid[idx] == 0u)
        return;

    const GameTile &gt = battleMap.at(col, row);
    const float ox = ax;
    const float oy = ay - static_cast<float>(gt.height) * halfTH;

    const FColor &overlayColor =
        spawnGrid[idx] == 1u ? COL_PLAYER_SPAWN : COL_ENEMY_SPAWN;

    const std::vector<Renderer::Vertex> verts = {
        {{ox, oy - halfTH}, overlayColor},
        {{ox + halfTW, oy}, overlayColor},
        {{ox, oy + halfTH}, overlayColor},
        {{ox - halfTW, oy}, overlayColor}};

    const std::vector<int> indices = {0, 1, 2, 0, 2, 3};
    m_renderer->drawGeometry(verts, indices);
}

void BattleRenderer::drawRangeOverlayAt(int row, int col, float ax, float ay,
                                        float s, float halfTW, float halfTH,
                                        const BattleMap &battleMap,
                                        Color color) const
{
    const GameTile &gt = battleMap.at(col, row);
    const float ox = ax;
    const float oy = ay - static_cast<float>(gt.height) * halfTH;

    const std::vector<Renderer::Vertex> verts = {
        Renderer::Vertex{{ox, oy - halfTH}, color},
        Renderer::Vertex{{ox + halfTW, oy}, color},
        Renderer::Vertex{{ox, oy + halfTH}, color},
        Renderer::Vertex{{ox - halfTW, oy}, color}};

    const std::vector<int> indices = {0, 1, 2, 0, 2, 3};
    m_renderer->drawGeometry(verts, indices);
}
