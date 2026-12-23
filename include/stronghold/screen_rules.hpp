#pragma once
#include "stronghold/observation.hpp"
#include <variant>
namespace stronghold {
enum class ScreenCategory { Unknown, OutOfGame, OrdinaryInGame, SpecialInGame };
enum class OutOfGameScreen {
    DifficultySelection, ProtocolEntry, MainMenu, SettlementCompleted, SettlementInterrupted,
    CustomSquadOverview, CustomSquadSlots, CustomSquadOperators
};
enum class SpecialView { CovenantOverlay, RoleSkillOverlay };
enum class OrdinaryReason { RestAnchors, CombatStructure, BossCombatStructure, BossPanorama };
enum class RejectReason {
    UnsupportedDimensions, LoadingFeedback, ReconnectOverlay, ResultOverlay,
    SelectedOperator, GoalTooltip, InformationPage,
    CombatTransitionAnimation, InsufficientSupportedText, SkillTargeting
};

struct OutOfGame { OutOfGameScreen screen; };
struct OrdinaryRest {};
struct OrdinaryCombat {};
// Combat with the boss health bar, which covers the round box. The panorama view of the boss map hides the
// covenant bar, the view control and the deployment area, but keeps the bar, ESC and the countdown.
struct BossCombat { bool panorama = false; };
struct Special {
    SpecialView view;
};
struct Rejected { RejectReason reason; };
using Classification = std::variant<OutOfGame, OrdinaryRest, OrdinaryCombat, BossCombat, Special, Rejected>;
struct ClassifiedScreen {
    Classification classification;
    std::vector<std::string> evidence;
};
ClassifiedScreen classify(const ScreenObservations& observations);

enum class Stage { Rest, Combat, Waiting };
enum class FieldReason {
    ScreenNotSupported, StableRestPhaseText, NoSupportedVisibleTimer,
    UnreadableFunds, FundsIconNotSupported, FundsGlyphOutsideInterior,
    StableRestFundsText, UnreadableEnemyProgress, UnfinishedEnemyProgressAnchors,
    CompletedEnemyProgressWithoutPhaseAnchor, FinishedWaitingText, UnreadableTvTimer,
    RectifiedTvSecondsText, RoundBoxDigits, UnreadableRound, RoundCoveredByBossBar,
    CountdownDigits, UnreadableCountdown, RoundHiddenQuestionMarks
};
template <class T> struct Recognized { T value; };
struct Unknown {};
template <class T> struct Field {
    std::variant<Unknown, Recognized<T>> result;
    FieldReason reason = FieldReason::ScreenNotSupported;
    TextObservation reading;
    ModelIdentity model;
};
struct ParsedFields {
    Field<Stage> stage;
    Field<int> remaining_time, round, funds;
    std::vector<std::string> evidence;
};
ParsedFields parse_fields(OrdinaryRest screen, const ScreenObservations& observations);
ParsedFields parse_fields(OrdinaryCombat screen, const ScreenObservations& observations);
ParsedFields parse_fields(BossCombat screen, const ScreenObservations& observations);

const char* name(ScreenCategory category);
const char* name(SpecialView view);
const char* name(Stage stage);
const char* reason_name(OutOfGameScreen screen);
const char* reason_name(SpecialView view);
const char* reason_name(OrdinaryReason reason);
const char* reason_name(RejectReason reason);
const char* reason_name(FieldReason reason);
}
