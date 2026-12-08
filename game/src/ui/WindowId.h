#pragma once

enum class WindowId
{
    None,

    // Battle windows
    BattleActionMenu,
    BattleSystemMenu,
    BattleDeployment,
    BattleDeploymentConfirm,
    BattleDialog,
    BattleInspect,
    BattleInspectMenu,
    BattleSkillMenu,
    BattleUnitPanel,

    // Main game windows
    MainMenu,
    SaveList,
    SaveListDeleteConfirm,
    SaveLoadError,
    RewardNotice,
    LootClaim,

    // Party
    PartyInspect,
    PartyDetail,
    PartySkills,
    Equipment,
    Inventory,

    // Settings
    SettingsAudio,
    SettingsExitConfirm,
    SettingsGraphics,
    SettingsMenu,

    // World map
    WorldMap,
    WorldMapEncounterConfirm,
    WorldMapNodeEvents,
    WorldMapNodeInfo,
    WorldMapQuestComplete,

    // Rooms (full-screen town/party/journal scenes)
    RoomMenu,
    RoomMessage,
    RoomList,
    RoomConfirm,
    RoomInspect,

    // Shop
    ShopBuy,
    ShopSell,
};
