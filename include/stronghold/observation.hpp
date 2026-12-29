#pragma once
#include "stronghold/neural_text.hpp"
#include <array>
#include <cstdint>
namespace stronghold {
enum class Anchor { Left, Center, Right };
enum class Dock { Top, Middle, Bottom };
struct Region { Anchor anchor; Dock dock; int x, y, width, height; };
// Maps 1920x1200 reference regions onto a client frame laid out at scale
// min(W/1920, H/1080), with spare width and height given to the docked side.
class ReferenceView {
public:
    explicit ReferenceView(const Frame& source);
    Frame crop(Region region) const;
private:
    const Frame* source;
    // scale = numerator/denominator; crops work on a grid of 1/(2*denominator) source pixel.
    std::int64_t numerator, denominator;
};
// The supported layouts: UI scale at least 0.75 and aspect between the measured 4:3 and 2558x1343.
bool supported_layout(int width, int height);

enum class TextAnchor {
    LoadingFeedback, LoadingReconnect, DifficultyTitle, DifficultyStart,
    EntryDatabase, EntryObjectives, MainTerminal, MainTeam,
    InformationLeader, InformationTrainingFirst, InformationTrainingSecond,
    ResultOverlay, ResultSubtitle, SelectedAttackRange,
    RoundLabel, RestPhase, Ready, Refresh,
    ShopClose, CombatEscapeControl, CombatViewControl, CombatPhaseAnimation,
    WaitingPhase, BossProgress, SettlementTitle, SettlementLevel, SkillTargetPrompt, BossViewLabel,
    CustomSquadTab, CustomSquadSlotsTitle, CustomSquadOperatorsHint, Count
};
const char* text_anchor_name(TextAnchor anchor);

struct CombatStructureCounts {
    int return_red = 0, counter_white = 0, view_ring = 0, visible_regions = 0;
    // Playfield regions with visible contrast but too dark to count as visible_regions.
    int dark_regions = 0;
};
struct TransitionFlareCounts {
    int bloom = 0, max_bright_row = 0;
};
struct PhasePillCounts {
    int white = 0, colored = 0;
};
struct FundsLayoutCounts {
    int yellow_icon_pixels = 0;
    bool outside_glyph = false;
    std::size_t glyph_runs = 0;
};
// Reads of the skill name line in a role skill panel; all empty when no panel edge is found.
struct RoleSkillHeading {
    TextObservation text, alternate;
    TextObservation narrow;  // read only when text is certain but has no brackets
};
struct ModelIdentity {
    std::string model_sha256, dictionary_sha256;
};
struct ScreenObservations {
    std::array<TextObservation, static_cast<std::size_t>(TextAnchor::Count)> text;
    CombatStructureCounts combat_structure;
    TransitionFlareCounts transition_flare;
    PhasePillCounts phase_pill;
    int entry_bright_pixels = 0;  // bright label pixels on the protocol entry page; none while it fades to black
    int round_label_bright_pixels = 0;  // none while a choice page dims the HUD
    int boss_bar_red_pixels = 0;
    int transition_chevron_pixels = 0;
    FundsLayoutCounts funds_layout;
    int countdown_green_pixels = 0;
    int countdown_orange_pixels = 0;  // the digits turn orange for the last ten seconds; counted when they are not green
    std::size_t countdown_glyph_runs = 0;
    TextObservation covenant_activation;
    // The panel opens beside the role avatar: at the top right in rest, at the bottom right in combat.
    RoleSkillHeading rest_role_skill, combat_role_skill;
    TextObservation round_digits;
    TextObservation round_digits_inner;  // read only when round_digits is uncertain
    // The same crops read by the character model, only when the general model is uncertain about an enemy count.
    TextObservation rest_phase_characters, boss_progress_characters;
    TextObservation funds_digits, tv_timer, countdown_digits;
    std::string runtime_version;
    ModelIdentity general_model, character_model;

    const TextObservation& text_at(TextAnchor anchor) const {
        return text[static_cast<std::size_t>(anchor)];
    }
    bool countdown_present() const { return countdown_green_pixels>=250 || countdown_orange_pixels>=250; }
};
ScreenObservations observe(const ReferenceView& view, OcrModels& models);
}
