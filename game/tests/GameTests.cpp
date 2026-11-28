#include "battle/systems/BattleCameraController.h"
#include "battle/combat/PendingAttackController.h"
#include "battle/map/BattleMap.h"
#include "battle/map/Grid.h"
#include "battle/unit/Unit.h"
#include "data/SkillLoader.h"
#include "engine/renderer/Camera.h"
#include "systems/AudioManager.h"
#include "systems/QuestLog.h"
#include "ui/UIKeyRepeat.h"

#include <cmath>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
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

    void testTurnFocusAndVerticalTracking()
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

        const float x = camera.getOffset().x;
        ctx.followVertical = true;
        ctx.followTile = Vec2f{51.5f, 51.5f};
        ctx.followHeight = 1.f;
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        y = camera.tileToScreen(ctx.followTile).y - 16.f * camera.getZoom() * camera.getRenderScale();
        require(std::abs(y - view.y * 0.5f) < 1.f, "visual position not vertically centered");
        require(std::abs(camera.getOffset().x - x) < 1.f, "vertical follow broke horizontal dead zone");

        ctx.followTile = Vec2f{0.f, 0.f};
        for (int i = 0; i < 180; ++i)
            controller.update(1.f / 60.f, camera, view, ctx);
        Camera clamped = camera;
        clamped.clampToBounds();
        require(std::abs(clamped.getOffset().y - camera.getOffset().y) < 0.01f,
                "vertical follow escaped map bounds");

        ctx.followVertical = false;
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
        testTurnFocusAndVerticalTracking();
        testMovementCameraFollow();
        testAllEnemyTargets();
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
