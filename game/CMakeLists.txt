# This file is the single source of truth for the game executable target.
# Keep all game source/header registration here to avoid drift with the root
# CMakeLists.

set(GAME_SOURCES
    src/main.cpp

    src/scenes/BootState.cpp
    src/scenes/MainMenuState.cpp
    src/scenes/IntroState.cpp
    src/scenes/BattleState.cpp
    src/scenes/ResultState.cpp
    src/scenes/BattleLoader.cpp
    src/scenes/WorldMapState.cpp
    
    src/battle/map/Grid.cpp
    src/battle/unit/Unit.cpp
    src/battle/unit/UnitProgression.cpp
    src/battle/unit/SkillProgression.cpp
    src/battle/unit/RecruitmentRules.cpp
    src/inventory/Item.cpp
    src/inventory/Inventory.cpp
    src/inventory/EquipRules.cpp
    src/inventory/GearCatalog.cpp
    src/inventory/GearCategory.cpp
    src/battle/combat/TurnQueue.cpp
    src/battle/combat/CombatSystem.cpp
    src/battle/combat/SkillEffects.cpp
    src/battle/map/Pathfinder.cpp
    src/battle/map/MovementRange.cpp
    src/battle/map/AttackRange.cpp
    src/battle/map/BattleMap.cpp
    src/battle/unit/UnitFactory.cpp
    src/battle/controllers/AttackResolutionController.cpp
    src/battle/controllers/MovementAnimationController.cpp
    src/battle/combat/PendingAttackController.cpp
    src/battle/controllers/HumanTurnController.cpp
    src/battle/controllers/DialogueController.cpp
    src/battle/controllers/EnemyTurnController.cpp
    src/battle/BattleSession.cpp
    src/battle/controllers/DeploymentPhaseController.cpp
    src/battle/controllers/BattleMenuController.cpp
    src/battle/systems/DeploymentSystem.cpp
    src/battle/systems/BattleParticipantsBuilder.cpp
    src/battle/systems/CombatAnimationSystem.cpp
    src/battle/systems/CombatVfxLibrary.cpp
    src/battle/systems/BattleCameraController.cpp
    src/battle/systems/MovementCommitSystem.cpp
    src/battle/ui/UnitPanelWindow.cpp
    src/battle/ui/UnitInspectWindow.cpp
    src/battle/ui/DeploymentWindow.cpp
    
    src/ai/EnemyAI.cpp
    
    src/renderer/BattleRenderer.cpp
    src/renderer/BattleLayout.cpp
    src/renderer/BattleWorldProjection.cpp
    
    src/data/UnitLoader.cpp
    src/data/SkillLoader.cpp
    src/data/QuestLoader.cpp
    src/data/ShopStock.cpp
    src/data/TavernData.cpp
    src/data/SettingsManager.cpp
    
    src/config/BattleCatalog.cpp
    
    src/systems/RosterSystem.cpp
    src/systems/PartySystem.cpp
    src/systems/PartyContext.cpp
    src/systems/QuestLog.cpp
    src/systems/AudioManager.cpp
    
    src/events/BattleEventSystem.cpp

    src/settings/SettingsState.cpp
    src/settings/AudioSettings.cpp
    src/settings/GraphicsSettings.cpp
    src/settings/ui/SettingsRowWindow.cpp
    
    src/ui/Cursor.cpp
    src/ui/UIManager.cpp
    src/ui/ConfirmDialogs.cpp
    src/ui/DamagePreview.cpp
    src/ui/UIScale.cpp
    src/ui/UnitPortrait.cpp
    src/ui/FloatingTextSystem.cpp
    src/ui/UIKeyRepeat.cpp
    src/ui/kit/PanelKit.cpp
    src/ui/kit/RoomBackdrop.cpp
    
    src/ui/windows/ButtonMenuWindow.cpp
    src/ui/windows/ConfirmWindow.cpp
    src/ui/windows/DialogWindow.cpp
    src/ui/windows/InventoryWindow.cpp
    src/ui/windows/ShopWindow.cpp
    src/ui/windows/ListPanelWindow.cpp
    src/scenes/rooms/RoomScene.cpp
    src/scenes/rooms/RoomText.cpp
    src/scenes/rooms/TavernRoom.cpp
    src/scenes/rooms/ShopRoom.cpp
    src/scenes/rooms/TownRoom.cpp
    src/scenes/rooms/PartyRoom.cpp
    src/scenes/rooms/JournalRoom.cpp
    src/ui/windows/PartyWindow.cpp
    src/ui/windows/SkillProgressionWindow.cpp
    src/ui/windows/UnitDetailWindow.cpp
    
    )
    
    set(GAME_HEADERS
    src/scenes/BootState.h
    src/scenes/MainMenuState.h
    src/scenes/IntroState.h
    src/scenes/BattleState.h
    src/scenes/BattleLoader.h
    src/scenes/ResultState.h
    src/scenes/WorldMapState.h
    
    src/battle/map/Grid.h
    src/battle/unit/Unit.h
    src/battle/unit/UnitData.h
    src/battle/unit/UnitProgression.h
    src/battle/unit/SkillProgression.h
    src/battle/unit/RecruitmentRules.h
    src/battle/unit/StatusEffect.h
    src/inventory/Item.h
    src/inventory/Inventory.h
    src/inventory/Gear.h
    src/inventory/EquipRules.h
    src/inventory/GearCatalog.h
    src/battle/combat/TurnQueue.h
    src/battle/combat/CombatSystem.h
    src/battle/combat/SkillEffects.h
    src/battle/map/Pathfinder.h
    src/battle/map/MovementRange.h
    src/battle/map/AttackRange.h
    src/battle/map/RangeRule.h
    src/battle/map/GameTile.h
    src/battle/map/BattleMap.h
    src/battle/unit/UnitFactory.h
    src/battle/controllers/AttackResolutionController.h
    src/battle/controllers/MovementAnimationController.h
    src/battle/combat/PendingAttackController.h
    src/battle/controllers/HumanTurnController.h
    src/battle/controllers/DialogueController.h
    src/battle/controllers/EnemyTurnController.h
    src/battle/BattleSession.h
    src/battle/controllers/DeploymentPhaseController.h
    src/battle/controllers/BattleMenuController.h
    src/battle/systems/DeploymentSystem.h
    src/battle/systems/BattleParticipantsBuilder.h
    src/battle/systems/CombatAnimationSystem.h
    src/battle/systems/CombatVfxLibrary.h
    src/battle/systems/BattleCameraController.h
    src/battle/systems/MovementCommitSystem.h
    src/battle/ui/UnitPanelWindow.h
    src/battle/ui/UnitInspectWindow.h
    src/battle/ui/DeploymentWindow.h
    
    src/ai/EnemyAI.h
    
    src/renderer/BattleRenderer.h
    src/renderer/BattleLayout.h
    src/renderer/BattleRendererContext.h
    src/renderer/BattleWorldProjection.h
    
    src/data/UnitLoader.h
    src/data/SkillLoader.h
    src/data/QuestData.h
    src/data/QuestLoader.h
    src/data/ShopStock.h
    src/data/TavernData.h
    src/data/SettingsManager.h
    src/data/SaveManager.h
    
    src/config/BattleCatalog.h
    src/config/GameConstants.h
    src/config/UiTuning.h
    
    src/systems/RosterSystem.h
    src/systems/PartySystem.h
    src/systems/PartyContext.h
    src/systems/QuestLog.h
    src/systems/AudioManager.h
    
    src/settings/SettingsState.h
    src/settings/AudioSettings.h
    src/settings/GraphicsSettings.h
    src/settings/ui/SettingsRowWindow.h
    
    src/events/BattleEventSystem.h
    
    src/ui/Cursor.h
    src/ui/UITheme.h
    src/ui/UIEvent.h
    src/ui/UIWindow.h
    src/ui/UIManager.h
    src/ui/ConfirmDialogs.h
    src/ui/DamagePreview.h
    src/ui/UIScale.h
    src/ui/UnitPortrait.h
    src/ui/BattleMenuItem.h
    src/ui/FloatingTextSystem.h
    src/ui/UIUtils.h
    src/ui/ActionId.h
    src/ui/WindowId.h
    src/ui/UIKeyRepeat.h
    src/ui/kit/RoomTheme.h
    src/ui/kit/PanelKit.h
    src/ui/kit/RoomBackdrop.h
    src/inventory/GearCategory.h
    
    src/ui/windows/ButtonMenuWindow.h
    src/ui/windows/ConfirmWindow.h
    src/ui/windows/DialogWindow.h
    src/ui/windows/InventoryWindow.h
    src/ui/windows/ShopWindow.h
    src/ui/windows/ListPanelWindow.h
    src/scenes/rooms/RoomScene.h
    src/scenes/rooms/RoomText.h
    src/scenes/rooms/TavernRoom.h
    src/scenes/rooms/ShopRoom.h
    src/scenes/rooms/TownRoom.h
    src/scenes/rooms/PartyRoom.h
    src/scenes/rooms/JournalRoom.h
    src/ui/windows/PartyWindow.h
    src/ui/windows/SkillProgressionWindow.h
    src/ui/windows/UnitDetailWindow.h
    
    src/world/DefaultWorld.h
    src/world/WorldGraph.h
    src/world/WorldPathfinding.h
    )
    
    add_executable(game
    ${GAME_SOURCES}
    ${GAME_HEADERS}
)

# Make the working directory match the folder where game.exe is placed
set_target_properties(game PROPERTIES VS_DEBUGGER_WORKING_DIRECTORY "$(OutDir)")

# Header layout policy:
# - src/ is the active implementation and header tree for the game target.
# - add include/ only when a real public game API is introduced.
target_include_directories(game PRIVATE
    src
    ../engine/include
)

target_link_libraries(game PRIVATE
    TRPG::engine
    SDL3::SDL3
    SDL3_mixer::SDL3_mixer
)

if(BUILD_TESTING)
    add_executable(game_tests
        tests/GameTests.cpp
        src/ui/UIKeyRepeat.cpp
        src/ui/UIScale.cpp
        src/ui/UnitPortrait.cpp
        src/ui/windows/UnitDetailWindow.cpp
        src/systems/QuestLog.cpp
        src/systems/PartyContext.cpp
        src/systems/PartySystem.cpp
        src/data/QuestLoader.cpp
        src/battle/systems/BattleCameraController.cpp
        src/renderer/BattleLayout.cpp
        src/renderer/BattleWorldProjection.cpp
        src/battle/combat/PendingAttackController.cpp
        src/battle/combat/CombatSystem.cpp
        src/battle/combat/SkillEffects.cpp
        src/ai/EnemyAI.cpp
        src/battle/map/MovementRange.cpp
        src/battle/map/AttackRange.cpp
        src/battle/map/Grid.cpp
        src/battle/map/BattleMap.cpp
        src/battle/unit/Unit.cpp
        src/battle/unit/UnitProgression.cpp
        src/battle/unit/SkillProgression.cpp
        src/battle/unit/RecruitmentRules.cpp
        src/inventory/EquipRules.cpp
        src/inventory/GearCatalog.cpp
        src/inventory/Inventory.cpp
        src/inventory/Item.cpp
        src/inventory/GearCategory.cpp
        src/data/SkillLoader.cpp
        src/data/UnitLoader.cpp
        src/systems/AudioManager.cpp
        src/systems/RosterSystem.cpp
    )
    target_include_directories(game_tests PRIVATE src ../engine/include)
    target_link_libraries(game_tests PRIVATE TRPG::engine SDL3::SDL3 SDL3_mixer::SDL3_mixer SDL3_ttf::SDL3_ttf)
    if(WIN32)
        add_custom_command(TARGET game_tests POST_BUILD
            COMMAND ${CMAKE_COMMAND} -E copy_if_different
                $<TARGET_RUNTIME_DLLS:game_tests>
                $<TARGET_FILE_DIR:game_tests>
            COMMAND_EXPAND_LISTS)
    endif()
    add_test(NAME game_tests COMMAND game_tests)
    add_test(NAME game_corrupt_save_test COMMAND game_tests --corrupt-save)
    add_test(NAME game_campaign_loop_test COMMAND game_tests --campaign-loop)
    set_tests_properties(game_tests game_corrupt_save_test game_campaign_loop_test PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_SOURCE_DIR}"
        ENVIRONMENT "SDL_AUDIO_DRIVER=dummy")
endif()

# Automatically copy required runtime DLLs next to the executable on Windows.
if(WIN32)
    add_custom_command(TARGET game POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            $<TARGET_RUNTIME_DLLS:game>
            $<TARGET_FILE_DIR:game>
        COMMAND_EXPAND_LISTS
    )
endif()

# Copy the assets folder next to the executable so the game can find them at runtime.
add_custom_command(TARGET game POST_BUILD
    COMMAND ${CMAKE_COMMAND} -E copy_directory
        "${CMAKE_CURRENT_SOURCE_DIR}/assets"
        "$<TARGET_FILE_DIR:game>/assets"
)
