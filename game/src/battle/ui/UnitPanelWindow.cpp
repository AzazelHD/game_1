#include "battle/ui/UnitPanelWindow.h"

#include "battle/unit/Unit.h"
#include "config/GameConstants.h"
#include "config/UiTuning.h"
#include "engine/math/Rect.h"
#include "engine/math/Vec2.h"
#include "engine/renderer/Font.h"
#include "engine/renderer/Renderer.h"
#include "engine/renderer/Aligment.h"
#include "engine/renderer/Color.h"
#include "ui/UITheme.h"
#include "ui/WindowId.h"
#include "ui/UnitPortrait.h"

#include <algorithm>
#include <cmath>
#include <cstdio>

namespace
{
    namespace H = Tuning::CombatHud;
    constexpr float kRailInset = Tuning::Rails::kContentInset;
    constexpr float kCardTop = Tuning::Rails::kCardTop;
    constexpr float kCardFooterReserve = Tuning::Rails::kCardFooterReserve;
    constexpr float kCardPad = Tuning::Rails::kCardPadding;
    constexpr float kQueueTop = Tuning::Rails::kQueueTop;
    constexpr float kQueueRowMinHeight = Tuning::Rails::kQueueRowMinHeight;
    constexpr int kQueueEntryLimit = Tuning::Rails::kQueueEntryLimit;

    // Vertical rhythm of a rail card. Every measurement derives from the card's
    // inner width, so one rail tuning pass scales the whole card: a wide rail
    // gets a wide portrait and matching text block, a narrow one shrinks both
    // together instead of leaving the sprite at a fixed size.
    struct CardMetrics
    {
        float innerX = 0.0f;     // absolute left edge of the content column
        float innerW = 0.0f;
        float floorY = 0.0f;     // absolute ground line the sprite stands on
        float diameter = 0.0f;
        float nameY = 0.0f;
        float levelY = 0.0f;
        float hpY = 0.0f;
        float mpY = 0.0f;
        float expY = 0.0f;
        float coreBottom = 0.0f; // absolute bottom of the core block
    };

    float standardSpriteArea(float cardW)
    {
        return (cardW - 2.0f * kCardPad) * Tuning::Rails::kSpriteAreaRatio;
    }

    float cardCoreHeight(float cardW, float spriteArea)
    {
        return kCardPad + spriteArea + Tuning::Rails::kNameGap + Tuning::Rails::kNameHeight +
               Tuning::Rails::kLevelGap + Tuning::Rails::kLevelHeight +
               Tuning::Rails::kStatGap + Tuning::Rails::kStatHeight +
               Tuning::Rails::kStatGap + Tuning::Rails::kStatHeight +
               Tuning::Rails::kExpGap + Tuning::Rails::kExpBarHeight +
               Tuning::Rails::kCardBottomPadding;
    }

    float cardCoreHeight(float cardW)
    {
        return cardCoreHeight(cardW, standardSpriteArea(cardW));
    }

    CardMetrics measureCard(Rectf card, float spriteArea)
    {
        CardMetrics m;
        m.innerX = card.x + kCardPad;
        m.innerW = card.w - 2.0f * kCardPad;

        m.floorY = card.y + kCardPad + spriteArea;
        m.diameter = std::min(m.innerW * Tuning::Rails::kSpriteWidthRatio,
                              spriteArea - Tuning::Rails::kSpriteTopInset - Tuning::Rails::kWalkBobPx);

        m.nameY = m.floorY + Tuning::Rails::kNameGap;
        m.levelY = m.nameY + Tuning::Rails::kNameHeight + Tuning::Rails::kLevelGap;
        m.hpY = m.levelY + Tuning::Rails::kLevelHeight + Tuning::Rails::kStatGap;
        m.mpY = m.hpY + Tuning::Rails::kStatHeight + Tuning::Rails::kStatGap;
        m.expY = m.mpY + Tuning::Rails::kStatHeight + Tuning::Rails::kExpGap;
        m.coreBottom = m.expY + Tuning::Rails::kExpBarHeight + Tuning::Rails::kCardBottomPadding;
        return m;
    }

    CardMetrics measureCard(Rectf card)
    {
        return measureCard(card, standardSpriteArea(card.w));
    }

    constexpr Color kMuted{150, 158, 168, 255};
    constexpr Color kSurface{12, 15, 20, 150};
    constexpr Color kTrack{255, 255, 255, 44};
    constexpr int kPlacedPortraitDarken = Tuning::Rails::kPlacedPortraitDarken;

    struct CardInfo
    {
        std::string name;
        int level = 1;
        int hp = 0;
        int maxHp = 0;
        int mp = 0;
        int maxMp = 0;
        int exp = 0;
        int expToNext = 0;
        int team = -1;
        bool dim = false;
        bool placed = false;
    };

    Color teamAccent(int team)
    {
        switch (team)
        {
        case -1:
            return UITheme::NEUTRAL;
        case 0:
            return UITheme::PLAYER;
        case 1:
            return UITheme::ALLY;
        default:
            return UITheme::ENEMY;
        }
    }

    void drawText(Renderer *renderer, const Font *font, const std::string &text,
                  Rectf rect, Color color, HorizontalAlign align = HorizontalAlign::Left)
    {
        std::string fitted = text;
        if (renderer->measureText(font, fitted).x > rect.w)
        {
            while (!fitted.empty() && renderer->measureText(font, fitted + "...").x > rect.w)
                fitted.pop_back();
            fitted += "...";
        }
        renderer->renderTextInRect(font, fitted, rect, color, align, VerticalAlign::Middle,
                                   false, false, false);
    }

    std::string initialOf(const Unit &unit)
    {
        const std::string &name = unit.getName();
        return name.empty() ? std::string() : std::string(1, name.front());
    }

    std::string levelText(int level)
    {
        char buffer[16];
        std::snprintf(buffer, sizeof(buffer), "Lv %d", level);
        return buffer;
    }

    void fillBar(Renderer *renderer, Rectf track, float fraction, Color color)
    {
        renderer->setDrawColor(kTrack);
        renderer->fillRect(track);
        fraction = std::clamp(fraction, 0.0f, 1.0f);
        if (fraction > 0.0f)
        {
            renderer->setDrawColor(color);
            renderer->fillRect(Rectf{track.x, track.y, track.w * fraction, track.h});
        }
    }

    Color healthColor(float fraction)
    {
        if (fraction > 0.5f)
            return UITheme::Success;
        return fraction > 0.25f ? UITheme::Gold : UITheme::Danger;
    }

    // Caption on the left, value on the right and (when the maximum is known) a
    // slim bar underneath.
    void drawStat(Renderer *renderer, const Font *font, Rectf row, const char *caption,
                  int current, int maximum, Color barColor)
    {
        drawText(renderer, font, caption, Rectf{row.x, row.y, 32.0f, row.h - 5.0f}, kMuted);

        char value[32];
        if (maximum > 0)
            std::snprintf(value, sizeof(value), "%d / %d", current, maximum);
        else
            std::snprintf(value, sizeof(value), "%d", current);
        drawText(renderer, font, value,
                 Rectf{row.x + 32.0f, row.y, row.w - 32.0f, row.h - 5.0f},
                 UITheme::Text, HorizontalAlign::Right);

        if (maximum > 0)
            fillBar(renderer, Rectf{row.x, row.y + row.h - 3.0f, row.w, 3.0f},
                    current / static_cast<float>(maximum), barColor);
    }

    Rectf cardRect(Rectf rail, float extraHeight)
    {
        const float width = rail.w - 2.0f * kRailInset;
        const float height = cardCoreHeight(width) + extraHeight;
        // Position uses a fixed footer reserve so actor and target cards share the
        // same top edge whatever extra rows each one shows.
        const float slotHeight = cardCoreHeight(width) + kCardFooterReserve;
        return Rectf{rail.x + kRailInset, std::max(kCardTop, (rail.h - slotHeight) * 0.5f),
                     width, height};
    }

    // Placeholder for the unit sprite: a circle standing on a ground shadow and
    // hopping in a walk-cycle loop. `animate` drives the hop (static when false,
    // e.g. an already-deployed unit); `darkenAlpha` lays a black veil over the
    // sprite only (0 = none), used for deployed units and carousel neighbours.
    void drawWalkingSprite(Renderer *renderer, const Font *font, Vec2f footCenter,
                           float diameter, const CardInfo &info, float time,
                           bool animate, int darkenAlpha)
    {
        const float phase = animate
                                ? std::fabs(std::sin(time * Tuning::Rails::kWalkCycleHz * 3.14159265f))
                                : 0.0f;
        const float lift = phase * Tuning::Rails::kWalkBobPx;
        const float shadowW = diameter * (0.7f - 0.2f * phase);

        renderer->setDrawColor(Color{0, 0, 0, 70});
        renderer->fillRect(Rectf{footCenter.x - shadowW * 0.5f, footCenter.y - 2.0f, shadowW, 3.0f});

        const Vec2f center{footCenter.x, footCenter.y - 3.0f - diameter * 0.5f - lift};
        UnitPortrait::drawPlaceholderSprite(renderer, font, center, diameter, info.team,
                                            info.name.empty() ? std::string() : std::string(1, info.name.front()));

        if (darkenAlpha > 0)
        {
            renderer->setDrawColor(Color{0, 0, 0, static_cast<uint8_t>(std::clamp(darkenAlpha, 0, 255))});
            renderer->fillCircle(center, diameter * 0.5f);
        }
    }

    void drawUnitCard(Renderer *renderer, const Font *font, Rectf card, const CardInfo &info, float time,
                      float spriteArea)
    {
        renderer->setDrawColor(kSurface);
        renderer->fillRect(card);
        renderer->setDrawColor(teamAccent(info.team));
        renderer->fillRect(Rectf{card.x, card.y, card.w, 2.0f});

        const CardMetrics m = measureCard(card, spriteArea);

        drawWalkingSprite(renderer, font, Vec2f{card.x + card.w * 0.5f, m.floorY}, m.diameter, info, time,
                          /*animate=*/!info.dim, /*darkenAlpha=*/info.dim ? kPlacedPortraitDarken : 0);

        drawText(renderer, font, info.name, Rectf{m.innerX, m.nameY, m.innerW, Tuning::Rails::kNameHeight},
                 UITheme::Text, HorizontalAlign::Center);
        drawText(renderer, font, levelText(info.level),
                 Rectf{m.innerX, m.levelY, m.innerW, Tuning::Rails::kLevelHeight},
                 kMuted, HorizontalAlign::Center);

        const float hpFraction = info.maxHp > 0 ? info.hp / static_cast<float>(info.maxHp) : 1.0f;
        drawStat(renderer, font, Rectf{m.innerX, m.hpY, m.innerW, Tuning::Rails::kStatHeight}, "HP", info.hp,
                 info.maxHp, healthColor(hpFraction));
        drawStat(renderer, font, Rectf{m.innerX, m.mpY, m.innerW, Tuning::Rails::kStatHeight}, "MP", info.mp,
                 info.maxMp, UITheme::Info);

        if (info.expToNext > 0)
            fillBar(renderer, Rectf{m.innerX, m.expY, m.innerW, Tuning::Rails::kExpBarHeight},
                    info.exp / static_cast<float>(info.expToNext), UITheme::Gold);
    }

    // Only roster units carry progression, so only they show an XP bar.
    CardInfo infoFor(const Unit &unit)
    {
        CardInfo info;
        info.name = unit.getName();
        info.level = unit.getLevel();
        info.hp = unit.getCurrentHp();
        info.maxHp = unit.getMaxHp();
        info.mp = unit.getCurrentMp();
        info.maxMp = unit.getMaxMp();
        info.team = unit.getTeam();
        if (unit.getRosterInstanceId() >= 0)
        {
            info.exp = unit.getExp();
            info.expToNext = unit.expToNextLevel();
        }
        return info;
    }

    void renderActorCard(Renderer *renderer, const Font *font, const Unit &unit,
                         const std::string &actorAction, Rectf rail, float time)
    {
        const auto &statuses = unit.getStatuses();
        const bool hasAction = !actorAction.empty();
        const Rectf card = cardRect(rail, (hasAction ? 26.0f : 0.0f) + (statuses.empty() ? 0.0f : 24.0f));
        drawUnitCard(renderer, font, card, infoFor(unit), time, standardSpriteArea(card.w));

        const float innerX = card.x + kCardPad;
        const float innerW = card.w - 2.0f * kCardPad;
        float y = measureCard(card).coreBottom + 2.0f;
        if (hasAction)
        {
            drawText(renderer, font, actorAction, Rectf{innerX, y, innerW, 20.0f},
                     UITheme::SelectedText);
            y += 26.0f;
        }

        constexpr int kStatusSlots = 3;
        constexpr float kChipGap = 4.0f;
        const float chipWidth = (innerW - kChipGap * (kStatusSlots - 1)) / kStatusSlots;
        const std::size_t shown = std::min(statuses.size(), static_cast<std::size_t>(kStatusSlots - 1));
        for (std::size_t i = 0; i < statuses.size() && i <= shown; ++i)
        {
            const Rectf chip{innerX + static_cast<float>(i) * (chipWidth + kChipGap), y, chipWidth, 18.0f};
            if (i < shown || statuses.size() == shown + 1)
            {
                const StatusInfo &info = statusInfo(statuses[i].type);
                renderer->setDrawColor(info.harmful ? Color{150, 58, 62, 200} : Color{54, 128, 90, 200});
                renderer->fillRect(chip);
                drawText(renderer, font, info.abbr, chip, UITheme::Text, HorizontalAlign::Center);
            }
            else
            {
                char extra[16];
                std::snprintf(extra, sizeof(extra), "+%zu", statuses.size() - shown);
                renderer->setDrawColor(kTrack);
                renderer->fillRect(chip);
                drawText(renderer, font, extra, chip, kMuted, HorizontalAlign::Center);
            }
        }
    }

    void drawPredictionStat(Renderer *renderer, const Font *font, Rectf area, const std::string &value,
                            const char *caption, Color valueColor)
    {
        drawText(renderer, font, value, Rectf{area.x, area.y, area.w, 22.0f}, valueColor);
        drawText(renderer, font, caption, Rectf{area.x, area.y + 22.0f, area.w, 14.0f}, kMuted);
    }

    void renderTargetCard(Renderer *renderer, const Font *font, const Unit &unit, Rectf rail,
                          bool predictionVisible, int predictedDamage, float hitChance,
                          bool dealsDamage, float time)
    {
        const Rectf card = cardRect(rail, predictionVisible ? 46.0f : 0.0f);
        drawUnitCard(renderer, font, card, infoFor(unit), time, standardSpriteArea(card.w));
        if (!predictionVisible)
            return;

        char damage[16];
        if (dealsDamage)
            std::snprintf(damage, sizeof(damage), "%d", predictedDamage);
        else
            std::snprintf(damage, sizeof(damage), "--");
        char accuracy[16];
        std::snprintf(accuracy, sizeof(accuracy), "%.0f%%", hitChance);

        const float innerX = card.x + kCardPad;
        const float columnW = (card.w - 2.0f * kCardPad) * 0.5f;
        const float y = measureCard(card).coreBottom + 4.0f;
        drawPredictionStat(renderer, font, Rectf{innerX, y, columnW, 36.0f}, damage, "DAMAGE",
                           UITheme::SelectedText);
        drawPredictionStat(renderer, font, Rectf{innerX + columnW, y, columnW, 36.0f}, accuracy,
                           "HIT", UITheme::Text);
    }

    CardInfo infoFor(const RosterCarouselEntry &entry)
    {
        CardInfo info;
        info.name = entry.name;
        info.level = entry.level;
        info.hp = entry.hp;
        info.maxHp = entry.maxHp;
        info.mp = entry.mp;
        info.maxMp = entry.maxMp;
        info.exp = entry.exp;
        info.expToNext = entry.expToNext;
        info.team = entry.placed ? -1 : entry.team;
        info.dim = entry.placed;
        info.placed = entry.placed;
        return info;
    }

    // ---------------------------------------------------------------------
    // Deployment rails: the left roster carousel and the right focused-enemy
    // card + index.
    // ---------------------------------------------------------------------

    // Sprite stage height for a card that must fit `maxHeight`: the configured
    // ratio, shrunk (down to the minimum) when the rail is short.
    float fittedSpriteArea(float cardW, float maxHeight)
    {
        namespace D = Tuning::Rails::Deployment;
        const float innerW = cardW - 2.0f * kCardPad;
        const float preferred = innerW * D::kCardSpriteAreaRatio;
        const float overflow = cardCoreHeight(cardW, preferred) - maxHeight;
        return std::max(innerW * D::kMinCardSpriteRatio, preferred - std::max(0.0f, overflow));
    }

    void drawRailHeader(Renderer *renderer, const Font *font, Rectf rail,
                        const char *title, const std::string &rightText)
    {
        namespace D = Tuning::Rails::Deployment;
        const Rectf area{rail.x + kRailInset, D::kTitleTop, rail.w - 2.0f * kRailInset, D::kTitleHeight};
        drawText(renderer, font, title, area, kMuted);
        if (!rightText.empty())
            drawText(renderer, font, rightText, area, kMuted, HorizontalAlign::Right);
    }

    // Name on the left of the row, level hugging the right edge. The level is
    // measured rather than given a fixed slot so "Lv 10" is never truncated.
    void drawNameAndLevel(Renderer *renderer, const Font *font, Rectf row, float textX,
                          const std::string &name, int level, Color nameColor)
    {
        const std::string levelLabel = levelText(level);
        const float levelW = renderer->measureText(font, levelLabel).x + 2.0f;
        const float levelX = row.x + row.w - levelW - 6.0f;
        drawText(renderer, font, name, Rectf{textX, row.y, std::max(0.0f, levelX - 8.0f - textX), row.h},
                 nameColor);
        drawText(renderer, font, levelLabel, Rectf{levelX, row.y, levelW, row.h}, kMuted,
                 HorizontalAlign::Right);
    }

    void drawCheckMark(Renderer *renderer, Vec2f origin, Color color)
    {
        renderer->setDrawColor(color);
        renderer->drawLine(Vec2f{origin.x, origin.y + 4.0f}, Vec2f{origin.x + 3.0f, origin.y + 7.0f});
        renderer->drawLine(Vec2f{origin.x + 3.0f, origin.y + 7.0f}, Vec2f{origin.x + 9.0f, origin.y - 1.0f});
    }

    // One fixed-height unit row. The selected row is tinted and keeps the gold
    // team accent; placed units stay in the list, greyed, with a check.
    void drawIndexRow(Renderer *renderer, const Font *font, Rectf row, const CardInfo &info,
                      bool selected)
    {
        namespace D = Tuning::Rails::Deployment;
        renderer->setDrawColor(selected ? UITheme::SelectedBG : kSurface);
        renderer->fillRect(row);
        renderer->setDrawColor(selected ? UITheme::Gold : teamAccent(info.team));
        renderer->fillRect(Rectf{row.x, row.y, 2.0f, row.h});

        const float diameter = row.h * D::kIndexSpriteRatio;
        const Vec2f center{row.x + 9.0f + diameter * 0.5f, row.y + row.h * 0.5f};
        UnitPortrait::drawPlaceholderSprite(renderer, font, center, diameter, info.team,
                                            info.name.empty() ? std::string() : std::string(1, info.name.front()));
        if (info.placed)
        {
            renderer->setDrawColor(Color{0, 0, 0, static_cast<uint8_t>(D::kIndexPlacedDarken)});
            renderer->fillCircle(center, diameter * 0.5f);
        }

        const float textX = center.x + diameter * 0.5f + 8.0f;
        const std::string levelLabel = levelText(info.level);
        const float levelW = renderer->measureText(font, levelLabel).x + 2.0f;
        const float checkW = info.placed ? 14.0f : 0.0f;
        const float levelX = row.x + row.w - 6.0f - checkW - levelW;
        const Color nameColor = info.placed ? kMuted : (selected ? UITheme::SelectedText : UITheme::Text);
        drawText(renderer, font, info.name,
                 Rectf{textX, row.y, std::max(0.0f, levelX - 8.0f - textX), row.h}, nameColor);
        drawText(renderer, font, levelLabel, Rectf{levelX, row.y, levelW, row.h}, kMuted,
                 HorizontalAlign::Right);
        if (info.placed)
            drawCheckMark(renderer, Vec2f{row.x + row.w - 11.0f, row.y + row.h * 0.5f - 3.0f},
                          UITheme::Success);
    }

    // Geometry for the deployment left-rail carousel. The selected unit's card
    // stays in the centre slot, with compact rows above and below it.

    // Left-rail carousel geometry: two compact-row slots above and two below
    // the selected unit's card. The card always occupies the centre slot, so
    // its position never jumps while stepping; the window simply stops at the
    // ends (empty slots) instead of wrapping.
    struct CarouselLayout
    {
        int before = 0;
        int after = 0;
        int reserved = 0;
        float rowH = 0.0f;
        float gap = 0.0f;
        float cardH = 0.0f;
        float spriteArea = 0.0f;
        float prevTop = 0.0f;
        float cardY = 0.0f;
    };

    CarouselLayout layoutCarousel(float width, float bodyTop, float bodyBottom,
                                  int count, int selected, int maxNeighbors)
    {
        namespace D = Tuning::Rails::Deployment;
        CarouselLayout layout;
        if (count <= 0)
            return layout;

        selected = std::clamp(selected, 0, count - 1);
        layout.rowH = D::kIndexRowHeight;
        layout.gap = D::kCardToIndexGap;
        layout.reserved = std::max(0, maxNeighbors);

        const float bodyH = std::max(0.0f, bodyBottom - bodyTop);
        auto measureStack = [&]()
        {
            layout.before = std::min(selected, layout.reserved);
            layout.after = std::min(count - 1 - selected, layout.reserved);
            const int rows = 2 * layout.reserved;
            const float rowsH = static_cast<float>(rows) * layout.rowH;
            const float gapsH = static_cast<float>(rows) * layout.gap;
            layout.spriteArea = fittedSpriteArea(width, bodyH - rowsH - gapsH);
            layout.cardH = cardCoreHeight(width, layout.spriteArea);
            return rowsH + gapsH + layout.cardH;
        };

        float stackH = measureStack();
        while (stackH > bodyH && layout.reserved > 0)
        {
            --layout.reserved;
            stackH = measureStack();
        }

        const float stackTop = bodyTop + std::max(0.0f, (bodyH - stackH) * 0.5f);
        layout.cardY = stackTop + static_cast<float>(layout.reserved) * (layout.rowH + layout.gap);
        layout.prevTop = layout.cardY - layout.gap - layout.rowH -
                         static_cast<float>(std::max(0, layout.before - 1)) * (layout.rowH + layout.gap);
        return layout;
    }

    // Left rail while deploying: a finite carousel of the party roster. The
    // selected unit is a full card in the centre slot, with up to two previous
    // and two next units as compact rows. The window stops at the ends (empty
    // slots, no wrap), so the card stays put instead of sliding to the top.
    void renderRoster(Renderer *renderer, const Font *font, Rectf rail,
                      const std::vector<RosterCarouselEntry> &roster, int selected,
                      const DeploymentBriefing & /*briefing*/, float time)
    {
        namespace D = Tuning::Rails::Deployment;
        const int count = static_cast<int>(roster.size());
        if (count <= 0)
            return;

        selected = std::clamp(selected, 0, count - 1);

        int placed = 0;
        for (const RosterCarouselEntry &entry : roster)
            placed += entry.placed ? 1 : 0;
        drawRailHeader(renderer, font, rail, "PARTY ROSTER",
                       std::to_string(placed) + " / " + std::to_string(count) + " placed");

        const float width = rail.w - 2.0f * kRailInset;
        const float bodyTop = D::kTitleTop + D::kTitleHeight + D::kTitleToBodyGap;
        const float bodyBottom = rail.h - kRailInset - D::kIndexHintHeight;
        const CarouselLayout layout =
            layoutCarousel(width, bodyTop, bodyBottom, count, selected, 2);

        float y = layout.prevTop;
        for (int i = selected - layout.before; i < selected; ++i)
        {
            drawIndexRow(renderer, font, Rectf{rail.x + kRailInset, y, width, layout.rowH},
                         infoFor(roster[static_cast<std::size_t>(i)]), false);
            y += layout.rowH + layout.gap;
        }

        drawUnitCard(renderer, font,
                     Rectf{rail.x + kRailInset, layout.cardY, width, layout.cardH},
                     infoFor(roster[static_cast<std::size_t>(selected)]), time, layout.spriteArea);

        y = layout.cardY + layout.cardH + layout.gap;
        for (int i = selected + 1; i <= selected + layout.after; ++i)
        {
            drawIndexRow(renderer, font, Rectf{rail.x + kRailInset, y, width, layout.rowH},
                         infoFor(roster[static_cast<std::size_t>(i)]), false);
            y += layout.rowH + layout.gap;
        }

        drawText(renderer, font, "Q / E cycle    Enter place",
                 Rectf{rail.x + kRailInset, rail.h - kRailInset - D::kIndexHintHeight,
                       width, D::kIndexHintHeight},
                 kMuted);
    }

    // Turn queue, soonest first: the head row is the acting unit. The list is
    // centred vertically in the rail. Every row of the acting unit is tinted
    // gold, so the player can see when it moves again; the head row also glows.
    void renderTurnQueue(Renderer *renderer, const Font *font, Rectf rail, const Unit *actingUnit,
                         const std::vector<TurnEntry> &turns)
    {
        const float startX = rail.x + kRailInset;
        const float rowW = rail.w - 2.0f * kRailInset;

        const float available = std::max(0.0f, rail.h - 2.0f * kQueueTop);
        const float rowHeight = std::clamp(available / static_cast<float>(kQueueEntryLimit),
                                           kQueueRowMinHeight, Tuning::Rails::kQueueRowMaxHeight);
        const int visibleRows = static_cast<int>(available / rowHeight);
        const int count = std::min({kQueueEntryLimit, static_cast<int>(turns.size()), visibleRows});
        const float top = (rail.h - static_cast<float>(count) * rowHeight) * 0.5f;

        for (int i = 0; i < count; ++i)
        {
            const Unit *unit = turns[static_cast<std::size_t>(i)].unit;
            if (!unit)
                continue;

            const bool isActing = unit == actingUnit;
            const bool isHead = i == 0;
            const Rectf row{startX, top + static_cast<float>(i) * rowHeight, rowW, rowHeight - 2.0f};

            if (isHead)
            {
                for (int layer = Tuning::Rails::kQueueGlowLayers; layer >= 1; --layer)
                {
                    const float spread = static_cast<float>(layer) * Tuning::Rails::kQueueGlowSpread;
                    Color glow = UITheme::Gold;
                    glow.a = static_cast<uint8_t>(Tuning::Rails::kQueueGlowAlpha);
                    renderer->setDrawColor(glow);
                    renderer->fillRect(Rectf{row.x - spread, row.y - spread, row.w + 2.0f * spread,
                                             row.h + 2.0f * spread});
                }
            }
            if (isHead || isActing)
            {
                renderer->setDrawColor(kSurface);
                renderer->fillRect(row);
                if (isActing)
                {
                    Color tint = UITheme::Gold;
                    tint.a = static_cast<uint8_t>(Tuning::Rails::kQueueActingFillAlpha);
                    renderer->setDrawColor(tint);
                    renderer->fillRect(row);
                }
                renderer->setDrawColor(isActing ? UITheme::Gold : teamAccent(unit->getTeam()));
                renderer->fillRect(Rectf{row.x, row.y, 2.0f, row.h});
            }

            const float diameter = std::min(Tuning::Rails::kQueueSpriteDiameter, rowHeight - 4.0f);
            const Vec2f center{row.x + 10.0f + diameter * 0.5f, row.y + row.h * 0.5f};
            UnitPortrait::drawPlaceholderSprite(renderer, font, center, diameter,
                                                unit->getTeam(), initialOf(*unit));

            drawNameAndLevel(renderer, font, row, center.x + diameter * 0.5f + 8.0f, unit->getName(),
                             unit->getLevel(), isActing ? UITheme::Gold : UITheme::Text);
        }
    }

    // ---------------------------------------------------------------------
    // Full-window combat HUD (design-space cards floating over the world).
    // ---------------------------------------------------------------------

    // Compact horizontal actor card for the bottom-left corner. Deliberately
    // shorter than the deployment rail card so it does not cover the field.
    void drawCompactActorCard(Renderer *renderer, const Font *font, const Unit &unit,
                              const std::string &action, Rectf card)
    {
        renderer->setDrawColor(kSurface);
        renderer->fillRect(card);
        renderer->setDrawColor(teamAccent(unit.getTeam()));
        renderer->fillRect(Rectf{card.x, card.y, card.w, 3.0f});

        const float pad = 10.0f;
        const float diameter = card.h - 2.0f * pad - 20.0f;
        const Vec2f center{card.x + pad + diameter * 0.5f, card.y + card.h * 0.5f};
        UnitPortrait::drawPlaceholderSprite(renderer, font, center, diameter, unit.getTeam(),
                                            initialOf(unit));

        const float textX = card.x + pad + diameter + 12.0f;
        const float textW = std::max(0.0f, card.x + card.w - pad - textX);
        float y = card.y + pad;

        drawText(renderer, font, unit.getName(), Rectf{textX, y, textW, 20.0f}, UITheme::Text);
        y += 20.0f;
        drawText(renderer, font, levelText(unit.getLevel()), Rectf{textX, y, textW, 14.0f}, kMuted);
        y += 14.0f;
        const float hpFraction =
            unit.getMaxHp() > 0 ? unit.getCurrentHp() / static_cast<float>(unit.getMaxHp()) : 1.0f;
        drawStat(renderer, font, Rectf{textX, y, textW, 18.0f}, "HP", unit.getCurrentHp(),
                 unit.getMaxHp(), healthColor(hpFraction));
        y += 18.0f;
        drawStat(renderer, font, Rectf{textX, y, textW, 18.0f}, "MP", unit.getCurrentMp(),
                 unit.getMaxMp(), UITheme::Info);
        y += 18.0f;
        if (!action.empty())
            drawText(renderer, font, action, Rectf{textX, y, textW, 16.0f}, UITheme::SelectedText);
    }

    // Bottom-right target panel. Shows every unit caught by the locked
    // attack/skill (scrolling the visible window with the focus) and the
    // focused target's prediction at the bottom.
    void drawTargetPanel(Renderer *renderer, const Font *font, Rectf area,
                         const std::vector<const Unit *> &targets, const Unit *focused,
                         bool predictionVisible, int predictedDamage, float hitChance,
                         bool dealsDamage, bool selectingTarget)
    {
        std::vector<const Unit *> living;
        living.reserve(targets.size());
        for (const Unit *unit : targets)
        {
            if (unit && !unit->isDead())
                living.push_back(unit);
        }
        if (living.empty())
            return;

        int focusedIndex = 0;
        for (std::size_t i = 0; i < living.size(); ++i)
        {
            if (living[i] == focused)
            {
                focusedIndex = static_cast<int>(i);
                break;
            }
        }

        constexpr int kMaxRows = H::kTargetMaxRows;
        const int count = static_cast<int>(living.size());
        const int shown = std::min(count, kMaxRows);
        constexpr float kPad = H::kTargetPad;
        constexpr float kHeaderH = H::kTargetHeaderHeight;
        constexpr float kRowH = H::kTargetRowHeight;
        constexpr float kFooterH = H::kTargetFooterHeight;
        const float predictionH = predictionVisible ? H::kTargetPredictionHeight : 0.0f;
        const float panelH = kPad * 2.0f + kHeaderH + static_cast<float>(shown) * kRowH +
                             predictionH + kFooterH;
        const Rectf panel{area.x, area.y + area.h - panelH, area.w, panelH};

        renderer->setDrawColor(kSurface);
        renderer->fillRect(panel);
        renderer->setDrawColor(UITheme::Gold);
        renderer->fillRect(Rectf{panel.x, panel.y, panel.w, 2.0f});

        const float innerX = panel.x + kPad;
        const float innerW = panel.w - 2.0f * kPad;
        drawText(renderer, font, count > 1 ? "TARGETS" : "TARGET",
                 Rectf{innerX, panel.y + kPad, innerW, kHeaderH}, kMuted);
        if (count > 1)
        {
            const std::string counter =
                std::to_string(focusedIndex + 1) + " / " + std::to_string(count);
            drawText(renderer, font, counter, Rectf{innerX, panel.y + kPad, innerW, kHeaderH},
                     UITheme::Text, HorizontalAlign::Right);
        }

        const int first = std::clamp(focusedIndex - shown / 2, 0, std::max(0, count - shown));
        float y = panel.y + kPad + kHeaderH;
        for (int i = first; i < first + shown; ++i)
        {
            const Unit *unit = living[static_cast<std::size_t>(i)];
            const bool isFocus = i == focusedIndex;
            const Rectf row{innerX, y, innerW, kRowH - 4.0f};

            if (isFocus)
            {
                renderer->setDrawColor(UITheme::SelectedBG);
                renderer->fillRect(row);
            }
            renderer->setDrawColor(isFocus ? UITheme::Gold : teamAccent(unit->getTeam()));
            renderer->fillRect(Rectf{row.x, row.y, 2.0f, row.h});

            constexpr float kSpriteD = 24.0f;
            const Vec2f center{row.x + 6.0f + kSpriteD * 0.5f, row.y + row.h * 0.5f};
            UnitPortrait::drawPlaceholderSprite(renderer, font, center, kSpriteD,
                                                unit->getTeam(), initialOf(*unit));

            const float textX = center.x + kSpriteD * 0.5f + 8.0f;
            const std::string hp =
                std::to_string(unit->getCurrentHp()) + " / " + std::to_string(unit->getMaxHp());
            const float hpW = renderer->measureText(font, hp).x + 2.0f;
            const float nameW = std::max(0.0f, row.x + row.w - hpW - 10.0f - textX);
            drawText(renderer, font, unit->getName(), Rectf{textX, row.y + 2.0f, nameW, 18.0f},
                     isFocus ? UITheme::SelectedText : UITheme::Text);
            drawText(renderer, font, levelText(unit->getLevel()),
                     Rectf{textX, row.y + 20.0f, nameW, 14.0f}, kMuted);
            drawText(renderer, font, hp,
                     Rectf{row.x + row.w - hpW - 6.0f, row.y + 2.0f, hpW, 18.0f}, UITheme::Text);

            const float hpFraction =
                unit->getMaxHp() > 0 ? unit->getCurrentHp() / static_cast<float>(unit->getMaxHp())
                                     : 1.0f;
            fillBar(renderer,
                    Rectf{textX, row.y + row.h - 3.0f,
                          std::max(0.0f, row.x + row.w - textX - 6.0f), 3.0f},
                    hpFraction, healthColor(hpFraction));
            y += kRowH;
        }

        if (predictionVisible)
        {
            char damage[16];
            if (dealsDamage)
                std::snprintf(damage, sizeof(damage), "%d", predictedDamage);
            else
                std::snprintf(damage, sizeof(damage), "--");
            char accuracy[16];
            std::snprintf(accuracy, sizeof(accuracy), "%.0f%%", hitChance);

            const float columnW = innerW * 0.5f;
            const float py = panel.y + kPad + kHeaderH + static_cast<float>(shown) * kRowH + 4.0f;
            drawPredictionStat(renderer, font, Rectf{innerX, py, columnW, 36.0f}, damage,
                               "DAMAGE", UITheme::SelectedText);
            drawPredictionStat(renderer, font, Rectf{innerX + columnW, py, columnW, 36.0f},
                               accuracy, "HIT", UITheme::Text);
        }

        const std::string hint = selectingTarget ? "Enter select    Back"
                                 : count > 1 ? "Q/E cycle    Enter attack    Back"
                                             : "Enter attack    Back";
        drawText(renderer, font, hint,
                 Rectf{innerX, panel.y + panel.h - kPad - kFooterH, innerW, kFooterH}, kMuted);
    }

    // Right deployment rail: a large showcase of the selected party unit. No
    // enemy list or briefing — those moved off the rail for now.
    void renderDeploymentArt(Renderer *renderer, const Font *font, Rectf rail,
                             const std::vector<RosterCarouselEntry> &roster, int selected)
    {
        namespace D = Tuning::Rails::Deployment;
        if (roster.empty())
            return;

        selected = std::clamp(selected, 0, static_cast<int>(roster.size()) - 1);
        const RosterCarouselEntry &entry = roster[static_cast<std::size_t>(selected)];

        drawRailHeader(renderer, font, rail, "UNIT", std::string());

        const Rectf body{rail.x + kRailInset,
                         D::kTitleTop + D::kTitleHeight + D::kTitleToBodyGap,
                         rail.w - 2.0f * kRailInset,
                         rail.h - (D::kTitleTop + D::kTitleHeight + D::kTitleToBodyGap) - kRailInset};
        if (body.h <= 0.0f)
            return;

        renderer->setDrawColor(kSurface);
        renderer->fillRect(body);
        renderer->setDrawColor(teamAccent(entry.team));
        renderer->fillRect(Rectf{body.x, body.y, body.w, 2.0f});

        const float diameter = std::min(body.w * 0.78f, body.h * 0.52f);
        const Vec2f center{body.x + body.w * 0.5f, body.y + body.h * 0.46f};
        UnitPortrait::drawPlaceholderSprite(renderer, font, center, diameter, entry.team,
                                            entry.name.empty() ? std::string()
                                                               : std::string(1, entry.name.front()));

        drawText(renderer, font, entry.name,
                 Rectf{body.x + 8.0f, body.y + body.h - 48.0f, body.w - 16.0f, 24.0f},
                 UITheme::Text, HorizontalAlign::Center);
        drawText(renderer, font, levelText(entry.level),
                 Rectf{body.x + 8.0f, body.y + body.h - 24.0f, body.w - 16.0f, 16.0f},
                 kMuted, HorizontalAlign::Center);
    }
}

UnitPanelWindow::UnitPanelWindow(WindowId id)
    : UIWindow(id, false, false)
{
}

void UnitPanelWindow::setSingle(const Unit *unit)
{
    m_hasRoster = false;
    m_roster.clear();
    m_railsVisible = true;
    m_deploymentMode = false;
    m_leftUnit = unit;
    m_rightUnit = nullptr;
    m_targetList.clear();
    m_targetFocused = nullptr;
    m_selectingTarget = false;
}

void UnitPanelWindow::setDuel(const Unit *left, const Unit *right, bool selectingTarget)
{
    m_hasRoster = false;
    m_roster.clear();
    m_railsVisible = true;
    m_deploymentMode = false;
    m_leftUnit = left;
    m_rightUnit = right;
    m_targetList.clear();
    m_targetFocused = right;
    m_selectingTarget = selectingTarget;
}

void UnitPanelWindow::setTargetList(std::vector<const Unit *> targets, const Unit *focused)
{
    m_targetList = std::move(targets);
    m_targetFocused = focused;
}

void UnitPanelWindow::setActorAction(std::string action)
{
    m_actorAction = std::move(action);
}

void UnitPanelWindow::setTargetPrediction(bool visible, int damage, float hitChance,
                                          bool dealsDamage)
{
    m_predictionVisible = visible;
    m_predictedDamage = damage;
    m_hitChance = hitChance;
    m_dealsDamage = dealsDamage;
}

void UnitPanelWindow::setDeploymentRail(const Unit *hovered, std::vector<const Unit *> enemies,
                                        DeploymentBriefing briefing)
{
    std::stable_sort(enemies.begin(), enemies.end(), [](const Unit *a, const Unit *b)
                     { return a->getSpeed() > b->getSpeed(); });

    m_railsVisible = true;
    m_deploymentMode = true;
    m_deploymentEnemies = std::move(enemies);
    m_briefing = std::move(briefing);

    // Keep the last inspected enemy in the card stage; default to the fastest.
    const bool focusStillPresent =
        m_deploymentFocus &&
        std::find(m_deploymentEnemies.begin(), m_deploymentEnemies.end(), m_deploymentFocus) !=
            m_deploymentEnemies.end();
    if (!focusStillPresent)
        m_deploymentFocus = m_deploymentEnemies.empty() ? nullptr : m_deploymentEnemies.front();
    if (hovered &&
        std::find(m_deploymentEnemies.begin(), m_deploymentEnemies.end(), hovered) !=
            m_deploymentEnemies.end())
        m_deploymentFocus = hovered;
}

void UnitPanelWindow::setRoster(std::vector<RosterCarouselEntry> entries, int selectedIndex)
{
    m_roster = std::move(entries);
    m_hasRoster = !m_roster.empty();
    m_railsVisible = true;
    m_leftUnit = nullptr;
    m_rosterSelected = m_hasRoster ? std::clamp(selectedIndex, 0, static_cast<int>(m_roster.size()) - 1) : 0;
}

void UnitPanelWindow::clearPreview()
{
    m_hasRoster = false;
    m_roster.clear();
    m_rosterSelected = 0;
    m_deploymentMode = false;
    m_targetList.clear();
    m_targetFocused = nullptr;
    if (!m_leftUnit && !m_rightUnit)
        m_railsVisible = false;
}

void UnitPanelWindow::clearPanels()
{
    m_leftUnit = nullptr;
    m_rightUnit = nullptr;
    m_hasRoster = false;
    m_roster.clear();
    m_rosterSelected = 0;
    m_deploymentFocus = nullptr;
    m_deploymentEnemies.clear();
    m_railsVisible = false;
    m_deploymentMode = false;
    m_combatHudVisible = false;
    m_targetList.clear();
    m_targetFocused = nullptr;
    m_upcomingTurns.clear();
}

void UnitPanelWindow::handleInput(const Input & /*input*/)
{
}

void UnitPanelWindow::update(float dt)
{
    m_animTime += dt;
}

void UnitPanelWindow::render(Renderer *renderer) const
{
    if (!renderer || !m_font || !m_combatHudVisible || m_hasRoster || m_deploymentMode)
        return;

    constexpr float kMargin = H::kMargin;
    constexpr float kActorW = H::kActorWidth;
    constexpr float kActorH = H::kActorHeight;
    const float viewW = GameConstants::VIEW_W;
    const float viewH = GameConstants::VIEW_H;

    if (m_leftUnit)
        drawCompactActorCard(renderer, m_font, *m_leftUnit, m_actorAction,
                             Rectf{kMargin, viewH - kMargin - kActorH, kActorW, kActorH});

    std::vector<const Unit *> upcoming;
    for (const TurnEntry &entry : m_upcomingTurns)
    {
        if (entry.unit && !entry.unit->isDead())
            upcoming.push_back(entry.unit);
        if (upcoming.size() == 4)
            break;
    }
    if (!upcoming.empty())
    {
        constexpr float width = 300.0f;
        constexpr float rowHeight = 24.0f;
        const int count = static_cast<int>(upcoming.size());
        const Rectf panel{viewW - kMargin - width, kMargin, width,
                          28.0f + static_cast<float>(count) * rowHeight};
        renderer->setDrawColor(kSurface);
        renderer->fillRect(panel);
        drawText(renderer, m_font, "Turns: full move + action",
                 Rectf{panel.x + 10.0f, panel.y + 2.0f, panel.w - 20.0f, 24.0f}, kMuted);
        for (int i = 0; i < count; ++i)
        {
            const Unit *unit = upcoming[static_cast<std::size_t>(i)];
            const float y = panel.y + 28.0f + static_cast<float>(i) * rowHeight;
            renderer->setDrawColor(teamAccent(unit->getTeam()));
            renderer->fillRect(Rectf{panel.x + 10.0f, y + 4.0f, 4.0f, rowHeight - 8.0f});
            drawText(renderer, m_font, std::to_string(i + 1) + ". " + unit->getName(),
                     Rectf{panel.x + 22.0f, y, panel.w - 32.0f, rowHeight},
                     i == 0 ? UITheme::Gold : UITheme::Text);
        }
    }

    if (!m_targetList.empty() || m_rightUnit)
    {
        const std::vector<const Unit *> targets =
            !m_targetList.empty() ? m_targetList : std::vector<const Unit *>{m_rightUnit};
        const Rectf area{viewW - kMargin - H::kTargetWidth,
                         viewH - kMargin - H::kTargetMaxHeight, H::kTargetWidth,
                         H::kTargetMaxHeight};
        drawTargetPanel(renderer, m_font, area, targets, m_targetFocused, m_predictionVisible,
                        m_predictedDamage, m_hitChance, m_dealsDamage, m_selectingTarget);
    }
}

void UnitPanelWindow::renderRails(Renderer *renderer, Rectf leftRail, Rectf rightRail,
                                  const std::vector<TurnEntry> &upcomingTurns) const
{
    if (!renderer || !m_font || !m_railsVisible)
        return;

    if (m_hasRoster)
    {
        renderRoster(renderer, m_font, leftRail, m_roster, m_rosterSelected, m_briefing, m_animTime);
        renderDeploymentArt(renderer, m_font, rightRail, m_roster, m_rosterSelected);
    }
    else if (m_leftUnit)
    {
        renderActorCard(renderer, m_font, *m_leftUnit, m_actorAction, leftRail, m_animTime);
        if (m_rightUnit)
            renderTargetCard(renderer, m_font, *m_rightUnit, rightRail, m_predictionVisible,
                             m_predictedDamage, m_hitChance, m_dealsDamage, m_animTime);
        else
            renderTurnQueue(renderer, m_font, rightRail, m_leftUnit, upcomingTurns);
    }
}
