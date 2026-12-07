#pragma once
#include "stronghold/observation.hpp"
#include <variant>
namespace stronghold {
enum class ScreenCategory { Unknown, OutOfGame, OrdinaryInGame, SpecialInGame };
enum class OutOfGameScreen { DifficultySelection, ProtocolEntry, MainMenu };
enum class SpecialView { Information, Result };
enum class SpecialMatch { Information, ScrolledInformation, Result };
enum class OrdinaryReason { RestAnchors, CombatStructure };
enum class RejectReason {
    UnsupportedDimensions, LoadingFeedback, ReconnectOverlay, ResultOverlay,
    SelectedOperator, ResourceTooltip, GoalTooltip, CovenantTooltip,
    CombatTransitionAnimation, InsufficientSupportedText
};

struct OutOfGame { OutOfGameScreen screen; };
struct OrdinaryRest { bool shop_expanded; };
struct OrdinaryCombat {};
struct Special {
    SpecialMatch match;
    SpecialView view() const;
};
struct Rejected { RejectReason reason; };
using Classification = std::variant<OutOfGame, OrdinaryRest, OrdinaryCombat, Special, Rejected>;
struct ClassifiedScreen {
    Classification classification;
    std::vector<std::string> evidence;
};
ClassifiedScreen classify(const ScreenObservations& observations);

enum class Stage { Rest, Combat, Waiting };
enum class FieldReason {
    ScreenNotSupported, StableRestPhaseText, NoSupportedVisibleTimer,
    ShopCollapsed, UnreadableFunds, FundsIconNotSupported, FundsGlyphOutsideInterior,
    StableRestFundsText, UnreadableEnemyProgress, UnfinishedEnemyProgressAnchors,
    CompletedEnemyProgressWithoutPhaseAnchor, FinishedWaitingText, UnreadableTvTimer,
    RectifiedTvSecondsText, RoundBoxDigits, UnreadableRound, CountdownDigits, UnreadableCountdown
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
ParsedFields parse_fields(OrdinaryRest layout, const ScreenObservations& observations);
ParsedFields parse_fields(OrdinaryCombat layout, const ScreenObservations& observations);

const char* name(ScreenCategory category);
const char* name(SpecialView view);
const char* name(Stage stage);
const char* reason_name(OutOfGameScreen screen);
const char* reason_name(SpecialMatch match);
const char* reason_name(OrdinaryReason reason);
const char* reason_name(RejectReason reason);
const char* reason_name(FieldReason reason);
}
