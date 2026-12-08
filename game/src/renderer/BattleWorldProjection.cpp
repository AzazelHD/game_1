#include "renderer/BattleWorldProjection.h"

#include "engine/renderer/Camera.h"
#include "engine/data/TileMapData.h"
#include "engine/math/MathUtils.h"
#include "battle/map/BattleMap.h"

namespace battleworld
{
    Vec2f tileSurfaceIso(Vec2i tilePos, Vec2f tileSize, float height)
    {
        Vec2f iso = tileToIso(tilePos, static_cast<int>(tileSize.x), static_cast<int>(tileSize.y));
        iso.y -= height * tileSize.y * 0.5f;
        return iso;
    }

    Vec2f tileSurfaceIso(const BattleMap &map, Vec2i tilePos, int tileWidth, int tileHeight)
    {
        const float height = map.isValid(tilePos.x, tilePos.y)
                                 ? static_cast<float>(map.at(tilePos.x, tilePos.y).height)
                                 : 0.0f;
        return tileSurfaceIso(tilePos, Vec2f{static_cast<float>(tileWidth),
                                            static_cast<float>(tileHeight)}, height);
    }

    Vec2f unitCenterIso(Vec2i tilePos, Vec2f tileSize, float height)
    {
        Vec2f iso = tileSurfaceIso(tilePos, tileSize, height);
        iso.y -= tileSize.y * 0.5f + kUnitFloatOffset;
        return iso;
    }

    Vec2f unitCenterIso(const BattleMap &map, Vec2i tilePos, int tileWidth, int tileHeight)
    {
        Vec2f iso = tileSurfaceIso(map, tilePos, tileWidth, tileHeight);
        iso.y -= static_cast<float>(tileHeight) * 0.5f + kUnitFloatOffset;
        return iso;
    }

    Vec2f tileFeetAnchor(const AnchorContext &ctx, Vec2i tilePos)
    {
        if (!ctx.camera.isTileInsideMap(tilePos))
            return ctx.camera.tileToScreen(tilePos);

        const float s = static_cast<float>(ctx.scale) * ctx.camera.getZoom();
        const float halfTH = static_cast<float>(ctx.mapData.tileHeight) * s * 0.5f;

        const Vec2f screenPos = ctx.camera.tileToScreen(tilePos);
        const float elev = static_cast<float>(ctx.battleMap.at(tilePos.x, tilePos.y).height) * halfTH;
        return {screenPos.x, screenPos.y - elev};
    }
}