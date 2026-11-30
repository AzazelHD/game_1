#include "battle/systems/BattleCameraController.h"
#include "battle/combat/PendingAttackController.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/unit/Unit.h"
#include "data/SkillLoader.h"
#include "engine/renderer/Camera.h"
#include "inventory/GearCategory.h"
#include "inventory/GearCatalog.h"
#include "renderer/BattleLayout.h"
#include "systems/AudioManager.h"
#include "systems/QuestLog.h"
#include "ui/UIKeyRepeat.h"
#include "ui/UITheme.h"
#include "ui/UnitPortrait.h"
#include "ui/windows/UnitDetailWindow.h"
#include "engine/renderer/Renderer.h"

#include <SDL3/SDL.h>
#include <SDL3_ttf/SDL_ttf.h>

#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <memory>
#include <stdexcept>

namespace
{
    void require(bool condition, const char *message)
    {
        if (!condition)
            throw std::runtime_error(message);
    }

    void testRepeat()
    {
        UIKeyRepeat repeat;
        repeat.start(0.35f, 0.09f);
        require(repeat.tick(0.f, true), "first press did not fire");
        for (int i = 0; i < 20; ++i)
            require(!repeat.tick(0.016f, true), "repeat fired before initial delay");
        require(repeat.tick(0.04f, true), "first repeat did not fire after delay");
        for (int i = 0; i < 5; ++i)
            require(!repeat.tick(0.016f, true), "repeat burst after initial delay");
        require(repeat.tick(0.016f, true), "steady repeat did not fire");
        require(!repeat.tick(0.f, false), "release fired");
        require(repeat.tick(0.f, true), "new press did not fire");
    }

    void testQuests()
    {
        QuestLog log;
        log.acceptAuto();
        require(log.isActive("first_watch"), "first watch not active");
        require(log.completeByNode(2, false).empty(), "victory quest completed without victory");
        require(!log.completeByNode(2, true).empty(), "victory did not complete quest");
        require(log.isCompleted("first_watch") && !log.isActive("first_watch"), "quest state incorrect");
        require(log.completeByNode(2, true).empty(), "completed quest rewarded twice");
        log.acceptAuto();
        log.acceptAll();
        require(!log.isActive("first_watch"), "completed quest was reactivated");
        QuestLog restored;
        require(restored.fromJson(log.toJson()), "quest save failed to load");
        require(restored.isCompleted("first_watch") && !restored.isActive("first_watch"), "quest save lost completion");
        auto inconsistent = log.toJson();
        inconsistent["active"].push_back("first_watch");
        require(restored.fromJson(inconsistent), "inconsistent quest save failed to load");
        require(!restored.isActive("first_watch"), "completed quest remained active on load");
    }

    void testCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        Vec2f screen = camera.tileToScreen(ctx.cursorTile);
        require(std::abs(screen.x - 320.f) < 1.f && std::abs(screen.y - 180.f) < 1.f,
                "turn-start cursor framing incorrect");
        ctx.cursorTile = Vec2i{54, 50};
        ctx.centerCursor = true;
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        screen = camera.tileToScreen(ctx.cursorTile);
        require(std::abs(screen.x - 320.f) < 1.f && std::abs(screen.y - 180.f) < 1.f,
                "target cursor framing incorrect");
        ctx.centerCursor = false;
        ctx.casterTile = Vec2i{50, 50};
        ctx.focusTile = Vec2i{54, 50};
        ctx.frameActionMidpoint = true;
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f actor = camera.tileToScreen(ctx.casterTile);
        const Vec2f target = camera.tileToScreen(ctx.focusTile);
        require(std::abs((actor.x + target.x) * 0.5f - 320.f) < 1.f &&
                    std::abs((actor.y + target.y) * 0.5f - 180.f) < 1.f,
                "action midpoint framing incorrect");
    }

    void testTargetSelectionPan()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        const float initial = camera.getOffset().x;
        ctx.centerCursor = true;
        ctx.centerOnIso = Vec2f{192.f, 1696.f};
        controller.update(0.05f, camera, view, ctx);
        const float first = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float second = camera.getOffset().x;
        require(first > initial && second - first > first - initial,
                "target pan did not accelerate from its starting point");
        controller.update(0.05f, camera, view, ctx);
        const float third = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float fourth = camera.getOffset().x;
        controller.update(0.05f, camera, view, ctx);
        const float fifth = camera.getOffset().x;
        require(fifth - fourth < fourth - third,
                "target pan did not decelerate as it approached");
        controller.update(0.05f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - (192.f - view.x * 0.5f)) < 1.f,
                "target pan did not settle promptly");

        ctx.centerOnIso = Vec2f{384.f, 1696.f};
        for (int i = 0; i < 2; ++i)
            controller.update(0.05f, camera, view, ctx);
        const Vec2f beforeRedirect = camera.getOffset();
        ctx.centerOnIso = Vec2f{-192.f, 1696.f};
        controller.update(0.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - beforeRedirect.x) < 0.01f,
                "changing targets snapped the camera");
        for (int i = 0; i < 6; ++i)
            controller.update(0.05f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - (-192.f - view.x * 0.5f)) < 1.f,
                "redirected target pan did not reach the new target");
    }

    void testSmallMapCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(5, 5);
        camera.setMapBoundsTopExtra(80.f);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{48.f, 112.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        const Vec2f initial = camera.getOffset();

        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{4, 4};
        ctx.centerOnIso = Vec2f{0.f, 128.f};
        for (int i = 0; i < 120; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting map moved while focusing a target");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "fitting map cannot finish target playback");

        ctx.centerOnIso.reset();
        ctx.followMovement = true;
        ctx.followTile = Vec2f{4.f, 4.f};
        controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting map moved while following a unit");
    }

    void testCameraWithOneFittingAxis()
    {
        Camera camera;
        const Vec2f view{640.f, 600.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(20, 5);
        camera.setMapBoundsTopExtra(80.f);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{48.f, 112.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        const Vec2f initial = camera.getOffset();

        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{10, 2};
        ctx.centerOnIso = Vec2f{400.f, 300.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) > 10.f,
                "overflowing axis did not focus");
        require(std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "fitting axis moved during target focus");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "fitting axis blocked target playback");
    }

    void testTurnFocusAfterViewportExpansion()
    {
        Camera camera;
        camera.setTileSize(64, 32);
        camera.setMapSize(5, 5);
        camera.setViewportSize(Vec2f{400.f, 360.f});
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        camera.clampToBounds(Camera::SmallMapFit::Frame);
        camera.setViewportSize(Vec2f{640.f, 360.f});
        const Vec2f start = camera.getOffset();
        Camera framed = camera;
        framed.clampToBounds(Camera::SmallMapFit::Frame);
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{2, 2};
        controller.startTurnFocus(ctx.cursorTile, 0, false);
        controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(camera.getOffset().x < start.x &&
                    camera.getOffset().x > framed.getOffset().x,
                "turn focus snapped instead of easing onto a newly fitting axis");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(std::abs(camera.getOffset().x - framed.getOffset().x) < 0.01f,
                "turn focus failed to frame the newly fitting map");
    }

    void testBattleIntroTimingAndCamera()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        camera.setOffset(Vec2f{-600.f, 1000.f});
        const Vec2f start = camera.getOffset();
        BattleCameraController controller;
        controller.startBattleIntro(camera, view, Vec2f{64.f, 32.f}, Vec2i{50, 50}, 0);
        require(controller.isBattleIntroActive() && !controller.isBattleIntroBannerVisible(),
                "battle intro did not begin with a quiet pause");
        controller.updateBattleIntro(0.19f, camera);
        require(camera.getOffset() == start && !controller.isBattleIntroBannerVisible(),
                "battle intro moved or showed its banner before the opening pause");
        controller.updateBattleIntro(0.02f, camera);
        require(controller.isBattleIntroBannerVisible(),
                "battle intro banner did not appear when the pan began");
        controller.updateBattleIntro(0.991f, camera);
        const Vec2f screen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(screen.x - 320.f) < 0.01f && std::abs(screen.y - 180.f) < 0.01f,
                "battle intro pan did not reach the first unit before the banner ended");
        require(controller.isBattleIntroActive() && !controller.isBattleIntroBannerVisible(),
                "battle intro did not remain locked for the final pause");
        const Vec2f settled = camera.getOffset();
        controller.updateBattleIntro(0.19f, camera);
        require(controller.isBattleIntroActive() && camera.getOffset() == settled,
                "battle intro moved or ended before the final pause finished");
        controller.updateBattleIntro(0.02f, camera);
        require(!controller.isBattleIntroActive() && camera.getOffset() == settled,
                "battle intro did not finish at the settled camera position");
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, view, ctx);
        require(camera.getOffset() == settled,
                "first turn changed the settled battle intro framing");
    }

    void testBattleIntroViewportChange()
    {
        Camera camera;
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(Vec2f{640.f, 360.f});
        camera.setOffset(Vec2f{-600.f, 1000.f});
        BattleCameraController controller;
        controller.startBattleIntro(camera, camera.getViewportSize(),
                                    Vec2f{64.f, 32.f}, Vec2i{50, 50}, 0);
        controller.updateBattleIntro(0.7f, camera);
        const Vec2f beforeResize = camera.getOffset();
        camera.setViewportSize(Vec2f{800.f, 450.f});
        controller.updateBattleIntro(0.f, camera);
        require(camera.getOffset() == beforeResize,
                "resizing during the battle intro snapped the camera");
        controller.updateBattleIntro(0.51f, camera);
        const Vec2f screen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(screen.x - 400.f) < 0.01f && std::abs(screen.y - 225.f) < 0.01f,
                "battle intro kept a stale target after the viewport changed");
        camera.setViewportSize(Vec2f{900.f, 500.f});
        controller.updateBattleIntro(0.f, camera);
        const Vec2f resizedScreen = camera.tileToScreen(Vec2i{50, 50});
        require(std::abs(resizedScreen.x - 450.f) < 0.01f && std::abs(resizedScreen.y - 250.f) < 0.01f,
                "resizing during the settled pause left a stale intro target");
        const Vec2f settled = camera.getOffset();
        controller.updateBattleIntro(0.2f, camera);
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, camera.getViewportSize(), ctx);
        require(camera.getOffset() == settled,
                "resizing during the intro caused a first-turn camera correction");
    }

    void testDeploymentLayoutHandoff()
    {
        for (const Vec2i output : {Vec2i{1280, 720}, Vec2i{1600, 900}, Vec2i{1920, 1080}})
        {
            const BattleLayout framed = computeBattleLayout(output.x, output.y, BattleLayoutMode::Framed);
            const BattleLayout full = computeBattleLayout(output.x, output.y, BattleLayoutMode::Fullscreen);
            Camera oldCamera;
            oldCamera.setTileSize(64, 32);
            oldCamera.setViewportSize(Vec2f{static_cast<float>(framed.playRect.w), static_cast<float>(output.y)});
            oldCamera.setRenderScale(static_cast<float>(framed.artScale));
            oldCamera.setZoom(framed.worldScale / framed.artScale);
            oldCamera.setOffset(Vec2f{-100.f, 230.f});
            Camera camera = oldCamera;
            camera.setViewportSize(Vec2f{static_cast<float>(output.x), static_cast<float>(output.y)});
            preserveBattleLayoutView(camera, oldCamera, framed, full);
            for (const Vec2i tile : {Vec2i{8, 9}, Vec2i{13, 2}})
            {
                const Vec2f oldPos = oldCamera.tileToScreen(tile);
                const Vec2f newPos = camera.tileToScreen(tile);
                require(std::abs(oldPos.x + framed.playRect.x - newPos.x) < 0.01f &&
                            std::abs(oldPos.y - newPos.y) < 0.01f,
                        "deployment-to-combat layout changed the on-screen map position");
            }
        }
    }

    void testCursorDeadZone()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        const Vec2f initial = camera.getOffset();
        ctx.cursorTile = Vec2i{51, 51};
        for (int i = 0; i < 60; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().x - initial.x) < 0.01f &&
                    std::abs(camera.getOffset().y - initial.y) < 0.01f,
                "cursor inside dead zone moved the camera");
    }

    void testTurnFocusAndTargetTracking()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{40, 40};
        controller.frameCursor(camera, view, ctx);
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        controller.update(1.f / 60.f, camera, view, ctx);
        float y = camera.tileToScreen(ctx.cursorTile).y;
        require(y > view.y * 0.5f + 1.f, "turn focus snapped rather than panned");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.tileToScreen(ctx.cursorTile).y - view.y * 0.5f) < 1.f,
                "turn focus did not settle");

        controller.startTurnFocus(Vec2i{70, 70}, 0);
        ctx.cursorTile = Vec2i{50, 50};
        const Vec2f interrupted = camera.getOffset();
        controller.update(1.f / 60.f, camera, view, ctx);
        require(std::abs(camera.getOffset().y - interrupted.y) < 1.f,
                "turn pan ignored changed cursor");

        controller.startTurnFocus(Vec2i{60, 60}, 0, false);
        controller.update(1.f / 60.f, camera, view, ctx);
        require(camera.getOffset().y > interrupted.y + 1.f,
                "enemy turn pan was interrupted by the player cursor");
        ctx.cursorTile = Vec2i{50, 50};
        controller.startTurnFocus(ctx.cursorTile, 0);
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);

        ctx.centerOnIso = Vec2f{0.f, 1760.f};
        ctx.quickCenter = true;
        require(!controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "distant target incorrectly marked as centered");
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f screen = camera.tileToScreen(Vec2i{55, 55});
        require(std::abs(screen.x - view.x * 0.5f) < 1.f &&
                    std::abs(screen.y - view.y * 0.5f) < 1.f,
                "global focus was not centered");
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "centered target not ready for playback");
        ctx.centerOnIso = Vec2f{0.f, -10000.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        require(controller.isCenteredOn(camera, view, *ctx.centerOnIso),
                "map bounds prevented playback readiness");
    }

    void testMovementCameraFollow()
    {
        Camera camera;
        const Vec2f view{640.f, 360.f};
        camera.setTileSize(64, 32);
        camera.setMapSize(100, 100);
        camera.setViewportSize(view);
        camera.setMapBoundsMargin(Vec2f{0.f, 0.f});
        BattleCameraController controller;
        BattleCameraController::Context ctx;
        ctx.tileSize = Vec2f{64.f, 32.f};
        ctx.cursorTile = Vec2i{50, 50};
        controller.frameCursor(camera, view, ctx);
        controller.startTurnFocus(Vec2i{70, 70}, 0, false);
        ctx.followMovement = true;
        ctx.followTile = Vec2f{50.f, 50.f};
        controller.update(1.f / 60.f, camera, view, ctx);

        for (int i = 1; i <= 30; ++i)
        {
            ctx.followTile = Vec2f{50.f + static_cast<float>(i) * 0.1f, 50.f};
            ctx.followHeight = static_cast<float>(i) * 0.05f;
            controller.update(1.f / 60.f, camera, view, ctx);
            Vec2f screen = camera.tileToScreen(ctx.followTile);
            screen.y -= ctx.followHeight * 16.f * camera.getZoom() * camera.getRenderScale();
            require(std::abs(screen.x - view.x * 0.5f) < 1.f &&
                        std::abs(screen.y - view.y * 0.5f) < 1.f,
                    "camera did not follow moving unit on both axes");
        }

        ctx.followMovement = false;
        controller.update(1.f / 60.f, camera, view, ctx);
        ctx.followMovement = true;
        ctx.followTile = Vec2f{70.f, 70.f};
        ctx.followHeight = 0.f;
        controller.update(1.f / 60.f, camera, view, ctx);
        const Vec2f screen = camera.tileToScreen(ctx.followTile);
        require(std::abs(screen.y - view.y * 0.5f) > 10.f,
                "new movement snapped instead of easing to its subject");

        ctx.followTile = Vec2f{0.f, 0.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        Camera clamped = camera;
        clamped.clampToBounds();
        require(std::abs(clamped.getOffset().x - camera.getOffset().x) < 0.01f &&
                    std::abs(clamped.getOffset().y - camera.getOffset().y) < 0.01f,
                "movement follow escaped map bounds");
    }

    void testAllEnemyTargets()
    {
        const SkillData skill = SkillLoader::load("assets/skills/debug_fire_all.json");
        require(skill.targetAllEnemies && skill.visualOnHit.id == "fire", "all-enemy skill was not loaded");
        UnitData data{};
        data.race = Race::Human;
        data.gender = Gender::Female;
        Unit caster(data, RaceData{}, GenderData{}, Vec2i{0, 0});
        Unit ally(data, RaceData{}, GenderData{}, Vec2i{1, 0});
        data.team = 1;
        Unit enemy(data, RaceData{}, GenderData{}, Vec2i{2, 0});
        Unit dead(data, RaceData{}, GenderData{}, Vec2i{3, 0});
        dead.kill();
        data.team = 2;
        Unit enemy2(data, RaceData{}, GenderData{}, Vec2i{9, 9});
        Grid grid(10, 10);
        TileMapData mapData;
        mapData.width = 10;
        mapData.height = 10;
        mapData.tileWidth = 64;
        mapData.tileHeight = 32;
        mapData.layers.emplace_back();
        BattleMap map;
        require(map.buildFrom(mapData), "test map failed to build");
        map.at(9, 9).height = 8;
        PendingAttackController pending;
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &skill, RangeRule{}, grid, map,
                      {&caster, &ally, &enemy, &dead, &enemy2, nullptr});
        require(pending.targets().size() == 2 && pending.focusedTarget() == &enemy,
                "all-enemy target filtering failed");
        require(pending.tiles().count(enemy2.getPosition()) == 1, "distant enemy not highlighted");
        const auto center = pending.focusedTargetCenter(map, 64, 32);
        require(center && std::abs(center->x - 64.f) < 0.01f &&
                    std::abs(center->y - 32.f) < 0.01f,
                "camera focus did not use the selected enemy");
        pending.cycleFocus(1);
        require(pending.focusedTarget() == &enemy2, "enemy focus did not cycle");
        const auto nextCenter = pending.focusedTargetCenter(map, 64, 32);
        require(nextCenter && std::abs(nextCenter->x) < 0.01f &&
                    std::abs(nextCenter->y - 160.f) < 0.01f,
                "camera focus did not follow the elevated selected enemy");
        pending.cycleFocus(1);
        require(pending.focusedTarget() == &enemy, "enemy focus did not wrap");
        pending.begin(&caster, enemy2.getPosition(), &enemy2, &skill, RangeRule{}, grid, map,
                      {&caster, &enemy, &enemy2});
        require(pending.focusedTarget() == &enemy2, "selected enemy was not focused");
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &skill, RangeRule{}, grid, map, {&caster, &ally, &dead});
        require(pending.empty(), "all-enemy cast accepted without living enemies");
        require(!pending.focusedTargetCenter(map, 64, 32), "empty targets have a center");

        const SkillData all = SkillLoader::load("tests/data/skill_all_units.json");
        require(all.targetAllUnits && !all.targetAllEnemies, "all-units skill was not loaded");
        pending.begin(&caster, Vec2i{0, 0}, nullptr, &all, RangeRule{}, grid, map,
                      {&caster, &ally, &enemy, &dead, &enemy2, nullptr});
        require(pending.targets().size() == 4 && pending.targets().front() == &caster &&
                    pending.tiles().count(enemy2.getPosition()) == 1,
                "all-units targeting missed caster, allies or distant elevated enemies");

        SkillData areaSkill;
        areaSkill.area = 2;
        RangeRule areaRule;
        areaRule.area = 2;
        pending.begin(&caster, Vec2i{1, 0}, nullptr, &areaSkill, areaRule, grid, map,
                      {&enemy, &ally});
        require(pending.targets().size() == 2, "area skill missed nearby units");
        pending.cycleFocus(1);
        const auto areaCenter = pending.focusedTargetCenter(map, 64, 32);
        require(areaCenter && std::abs(areaCenter->x - 32.f) < 0.01f &&
                    std::abs(areaCenter->y - 16.f) < 0.01f,
                "area skill camera did not follow selected target");
    }

    void testBattleInspectionShowsLiveState()
    {
        require(SDL_Init(0), "SDL initialization failed");
        require(TTF_Init(), "font initialization failed");
        {
            std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)> surface(
                SDL_CreateSurface(1280, 720, SDL_PIXELFORMAT_RGBA32), SDL_DestroySurface);
            require(surface != nullptr, "inspection test surface creation failed");
            std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)> backend(
                SDL_CreateSoftwareRenderer(surface.get()), SDL_DestroyRenderer);
            require(backend != nullptr, "inspection test renderer creation failed");
            Renderer renderer(backend.get());
            renderer.setLogicalPresentation(1280, 720, Renderer::PresentationMode::Letterbox);
            std::unique_ptr<Font> font(renderer.loadFont("assets/fonts/PixeloidSans.ttf", 20.f));
            require(font != nullptr, "inspection test font failed to load");

            UnitData data{};
            data.name = "Test";
            data.race = Race::Human;
            data.gender = Gender::Female;
            data.maxHp = 100;
            data.maxMp = 30;
            Unit unit(data, getRaceData(data.race), getGenderData(data.gender), Vec2i{0, 0});
            GearStatModifiers gearStats{};
            gearStats.maxHp = 20;
            gearStats.maxMp = 5;
            Gear gear(ItemDefinition{}, GearSlot::Body, false, WeaponHandedness::OneHanded,
                      false, AccessorySubtype::Ring, gearStats);
            EquipmentLoadout loadout{};
            loadout.slots[static_cast<std::size_t>(GearSlot::Body)] = &gear;
            unit.setResolvedEquipmentLoadout(loadout);
            GearCatalog catalog;
            const auto render = [&]()
            {
                renderer.clear(Color{0, 0, 0, 255});
                UnitDetailWindow window(WindowId::BattleInspect, unit, catalog);
                window.setFont(font.get());
                window.render(&renderer);
                renderer.present();
                const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
                return std::vector<unsigned char>(pixels, pixels + surface->pitch * surface->h);
            };
            const auto healthy = render();
            unit.setCurrentHp(40);
            unit.setCurrentMp(7);
            const auto injured = render();
            require(injured != healthy, "battle inspection hid current HP and MP");
            renderer.clear(Color{0, 0, 0, 255});
            renderer.setBlendMode(Renderer::BlendMode::Blend);
            renderer.setDrawColor(UITheme::PopupBG);
            renderer.fillRect(Rectf{40.f, 32.f, 1200.f, 656.f});
            UnitPortrait::render(&renderer, font.get(), unit, Vec2f{64.f, 50.f},
                                 UnitPortrait::PortraitStyle{.team = unit.getTeam()});
            renderer.present();
            const auto *pixels = static_cast<const unsigned char *>(surface->pixels);
            for (int y = 52; y < 164; ++y)
            {
                for (int x = 65; x < 333; ++x)
                {
                    const std::size_t offset =
                        static_cast<std::size_t>(y * surface->pitch + x * 4);
                    for (int channel = 0; channel < 4; ++channel)
                        require(injured[offset + channel] == pixels[offset + channel],
                                "battle inspection portrait disagrees with the live unit");
                }
            }
            unit.applyStatus(StatusType::Poison, 3, 5);
            const auto poisoned = render();
            require(poisoned != injured, "battle inspection hid the active status");
            unit.applyStatMod(StatKind::Attack, 9, 3);
            require(render() != poisoned, "battle inspection hid the temporary stat modifier");
        }
        TTF_Quit();
        SDL_Quit();
    }

    void testGearCategories()
    {
        const auto tabs = GearCategories::buildTabs({GearCategory::Shield, GearCategory::Sword, GearCategory::Shield});
        require(tabs.size() == 3, "tabs not deduplicated");
        require(tabs[0] == GearCategory::All, "All tab not first");
        require(tabs[1] == GearCategory::Sword && tabs[2] == GearCategory::Shield, "tabs not in enum order");
        require(GearCategories::buildTabs({}).size() == 1, "empty stock should only have All");

        require(GearCategories::cycle(0, -1, 3) == 2, "cycle did not wrap backwards");
        require(GearCategories::cycle(2, 1, 3) == 0, "cycle did not wrap forwards");
        require(GearCategories::cycle(0, 1, 0) == 0, "cycle with no tabs");

        require(GearCategories::matches(GearCategory::All, GearCategory::Bow), "All should match everything");
        require(GearCategories::matches(GearCategory::Bow, GearCategory::Bow), "same category should match");
        require(!GearCategories::matches(GearCategory::Bow, GearCategory::Mace), "different category matched");
    }

    void testAudio()
    {
        const auto suffix = std::chrono::steady_clock::now().time_since_epoch().count();
        const auto path = std::filesystem::temp_directory_path() /
                          ("trpg-audio-test-" + std::to_string(suffix) + ".wav");
        struct RemoveFile
        {
            std::filesystem::path path;
            ~RemoveFile()
            {
                std::error_code error;
                std::filesystem::remove(path, error);
            }
        } cleanup{path};
        const unsigned char header[] = {
            'R', 'I', 'F', 'F', 0x64, 0x1f, 0, 0, 'W', 'A', 'V', 'E',
            'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0, 1, 0,
            0x40, 0x1f, 0, 0, 0x40, 0x1f, 0, 0, 1, 0, 8, 0,
            'd', 'a', 't', 'a', 0x40, 0x1f, 0, 0};
        std::ofstream file(path, std::ios::binary);
        file.write(reinterpret_cast<const char *>(header), sizeof(header));
        for (int i = 0; i < 8000; ++i)
            file.put(static_cast<char>(128));
        file.close();
        require(file.good(), "could not create test audio");
        AudioManager &audio = AudioManager::instance();
        require(audio.initialize(), "dummy audio initialization failed");
        audio.setVolumes(0.5f, 0.25f);
        require(audio.playEffect(path.string()), "effect playback failed");
        require(audio.playMusic(path.string()), "music playback failed");
        audio.stopMusic();
        require(!audio.playEffect("assets/audio/does_not_exist.wav"), "missing effect was accepted");
        audio.shutdown();
    }
}

int main()
{
    try
    {
        testRepeat();
        testQuests();
        testCamera();
        testTargetSelectionPan();
        testSmallMapCamera();
        testCameraWithOneFittingAxis();
        testTurnFocusAfterViewportExpansion();
        testBattleIntroTimingAndCamera();
        testBattleIntroViewportChange();
        testDeploymentLayoutHandoff();
        testCursorDeadZone();
        testTurnFocusAndTargetTracking();
        testMovementCameraFollow();
        testAllEnemyTargets();
        testBattleInspectionShowsLiveState();
        testGearCategories();
        testAudio();
        std::cout << "game tests passed\n";
        return 0;
    }
    catch (const std::exception &error)
    {
        AudioManager::instance().shutdown();
        std::cerr << error.what() << '\n';
        return 1;
    }
}
