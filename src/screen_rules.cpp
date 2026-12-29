#include "stronghold/screen_rules.hpp"
#include <optional>
#include <regex>
#include <string_view>
#include <utility>
namespace stronghold {
namespace {
template <class Enum, std::size_t N>
const char* enum_name(Enum value, const char* const (&names)[N]) {
    return names[static_cast<std::size_t>(value)];
}

const TextObservation& append_text_evidence(std::vector<std::string>& evidence,const char* name,
                                            const TextObservation& reading) {
    evidence.push_back(std::string(name)+"="+reading.text+";confidence="+std::to_string(reading.confidence));
    return reading;
}

Field<int> parse_round(const ScreenObservations& observations,std::vector<std::string>& evidence) {
    const auto& digits=append_text_evidence(evidence,"round",observations.round_digits);
    static const std::regex one_or_two_digits("[0-9]{1,2}");
    Field<int> field{Unknown{},FieldReason::UnreadableRound,digits,observations.character_model};
    // The game hides the round as "??" in the rest round between the two boss fights; the model reads it at .949.
    if(digits.text=="??" && digits.confidence>=.9) {
        field.reason=FieldReason::RoundHiddenQuestionMarks;
    } else if(std::regex_match(digits.text,one_or_two_digits)) {
        if(digits.confidence<.95) {
            // An uncertain number needs a second, certain reading of the same number.
            const auto& inner=append_text_evidence(evidence,"round_inner",observations.round_digits_inner);
            if(inner.text!=digits.text || inner.confidence<.95) return field;
            field.reading=inner;
        }
        const int value=std::stoi(digits.text);
        if(value>=1 && value<=30) {
            field.result=Recognized<int>{value};
            field.reason=FieldReason::RoundBoxDigits;
        }
    }
    return field;
}

// The skill name sits alone on its line. Enemy preview bullets also start with a bracketed name, but
// their description continues after it.
std::string_view heading_name(std::string_view line) {
    for(const auto [open,close] : {std::pair<std::string_view,std::string_view>{"【","】"},{"[","]"}})
        if(line.size()>open.size()+close.size() && line.starts_with(open) && line.ends_with(close))
            return line.substr(open.size(),line.size()-open.size()-close.size());
    return {};
}

constexpr int funds_icon_min_pixels=200;

bool readable_funds(const ScreenObservations& observations) {
    const auto& amount=observations.funds_digits;
    return amount.confidence>=.95 && amount.text.size()==observations.funds_layout.glyph_runs &&
        std::regex_match(amount.text,std::regex("[0-9]{1,2}"));
}

bool visible_combat_structure(const ScreenObservations& observations,std::vector<std::string>& evidence) {
    const auto& counts=observations.combat_structure;
    evidence.push_back("combat_structure_return_red="+std::to_string(counts.return_red)+
        ";counter_white="+std::to_string(counts.counter_white)+";view_ring="+std::to_string(counts.view_ring)+
        ";visible_playfield_regions="+std::to_string(counts.visible_regions));
    // Require visible local contrast throughout the playfield, rather than a
    // surviving HUD above a black, flat, heavily dimmed or covered playfield.
    bool playfield=counts.visible_regions==6;
    // Some maps are dark in places. The result banner removes the countdown, so a visible one shows that
    // combat is still running and up to two regions may be dark.
    if(!playfield && observations.countdown_present()) {
        evidence.push_back("dark_playfield_regions="+std::to_string(counts.dark_regions));
        playfield=counts.visible_regions>=4 && counts.visible_regions+counts.dark_regions==6;
    }
    return counts.return_red>=3000 && counts.counter_white>=250 && counts.view_ring>=48 && playfield;
}
}

const char* name(ScreenCategory category) {
    static constexpr const char* names[]{"unknown","out_of_game","ordinary_in_game","special_in_game"};
    return enum_name(category,names);
}
const char* name(SpecialView view) {
    static constexpr const char* names[]{"covenant_overlay","role_skill_overlay"};
    return enum_name(view,names);
}
const char* name(Stage stage) {
    static constexpr const char* names[]{"rest","combat","waiting"};
    return enum_name(stage,names);
}
const char* reason_name(OutOfGameScreen screen) {
    static constexpr const char* names[]{
        "difficulty_selection_text","protocol_entry_text_anchors","main_menu_text_anchors",
        "match_settlement_completed","match_settlement_interrupted",
        "custom_squad_overview","custom_squad_slots","custom_squad_operators"
    };
    return enum_name(screen,names);
}
const char* reason_name(SpecialView view) {
    static constexpr const char* names[]{"covenant_panel_activation","role_skill_panel_heading"};
    return enum_name(view,names);
}
const char* reason_name(OrdinaryReason reason) {
    static constexpr const char* names[]{
        "stable_rest_text_anchors","reviewed_combat_control_and_playfield_structure",
        "boss_bar_combat_control_and_playfield_structure","boss_panorama_view_label"
    };
    return enum_name(reason,names);
}
const char* reason_name(RejectReason reason) {
    static constexpr const char* names[]{
        "unsupported_dimensions","unsupported_loading_feedback","unsupported_reconnect_overlay",
        "unsupported_result_overlay","unsupported_selected_operator",
        "unsupported_information_page",
        "unsupported_combat_transition_animation","insufficient_supported_text","unsupported_skill_targeting"
    };
    return enum_name(reason,names);
}
const char* reason_name(FieldReason reason) {
    static constexpr const char* names[]{
        "screen_not_supported","stable_rest_phase_text","no_supported_visible_timer",
        "unreadable_funds","funds_icon_not_supported","funds_glyph_outside_interior",
        "stable_rest_funds_text","unreadable_enemy_progress","unfinished_enemy_progress_anchors",
        "completed_enemy_progress_without_phase_anchor","finished_waiting_text","unreadable_tv_timer",
        "rectified_tv_seconds_text","round_box_digits","unreadable_round","round_covered_by_boss_bar","countdown_digits","unreadable_countdown",
        "round_hidden_question_marks"
    };
    return enum_name(reason,names);
}

ClassifiedScreen classify(const ScreenObservations& observations) {
    std::vector<std::string> evidence;
    const auto read=[&](TextAnchor anchor) -> const TextObservation& {
        return append_text_evidence(evidence,text_anchor_name(anchor),observations.text_at(anchor));
    };
    const auto finish=[&](Classification classification) {
        return ClassifiedScreen{classification,std::move(evidence)};
    };
    // Loading feedback can retain perfectly readable menu anchors underneath.
    const auto& feedback=read(TextAnchor::LoadingFeedback);
    if(feedback.confidence>=.9 && feedback.text.find("正在提交反馈")!=std::string::npos)
        return finish(Rejected{RejectReason::LoadingFeedback});
    const auto& reconnect=read(TextAnchor::LoadingReconnect);
    if(reconnect.confidence>=.9 && reconnect.text.find("等待重新连接中")!=std::string::npos)
        return finish(Rejected{RejectReason::ReconnectOverlay});

    const auto& title=read(TextAnchor::DifficultyTitle);
    const auto& start=read(TextAnchor::DifficultyStart);
    if(title.text=="请选择模拟难度" && title.confidence>=.95 &&
       start.text=="开始模拟" && start.confidence>=.95)
        return finish(OutOfGame{OutOfGameScreen::DifficultySelection});

    const auto& database=read(TextAnchor::EntryDatabase);
    const auto& objectives=read(TextAnchor::EntryObjectives);
    if(database.text=="协议数据库" && database.confidence>=.95 &&
       objectives.text=="关键目标" && objectives.confidence>=.95) {
        evidence.push_back("entry_bright_pixels="+std::to_string(observations.entry_bright_pixels));
        if(observations.entry_bright_pixels>=300) return finish(OutOfGame{OutOfGameScreen::ProtocolEntry});
    }
    const auto& terminal=read(TextAnchor::MainTerminal);
    const auto& team=read(TextAnchor::MainTeam);
    if(terminal.text=="终端" && terminal.confidence>=.8 && team.text=="编队" && team.confidence>=.9)
        return finish(OutOfGame{OutOfGameScreen::MainMenu});

    const auto& info_leader=read(TextAnchor::InformationLeader);
    const auto& info_first=read(TextAnchor::InformationTrainingFirst);
    const auto& info_second=read(TextAnchor::InformationTrainingSecond);
    const auto training=[](const TextObservation& line) {
        return line.confidence>=.90 && line.text.starts_with("特训敌人");
    };
    // The enemy sidebar remains pinned while the left pane scrolls.
    if(info_leader.text.ends_with("敌方领袖") && info_leader.confidence>=.80 &&
       training(info_first) && training(info_second))
        return finish(Rejected{RejectReason::InformationPage});

    const auto& result_title=read(TextAnchor::ResultOverlay);
    const auto& result_subtitle=read(TextAnchor::ResultSubtitle);
    if((result_title.confidence>=.8 && result_title.text.find("作战结束")!=std::string::npos) ||
       (result_subtitle.confidence>=.8 && result_subtitle.text.find("完美作战")!=std::string::npos))
        return finish(Rejected{RejectReason::ResultOverlay});
    // Ends the match in state synthesis, so every in-game banner is ruled out first.
    const auto& settlement=read(TextAnchor::SettlementTitle);
    const auto& level=read(TextAnchor::SettlementLevel);
    if(settlement.confidence>=.95 && level.confidence>=.9 && level.text.starts_with("规程等级")) {
        if(settlement.text=="模拟完成") return finish(OutOfGame{OutOfGameScreen::SettlementCompleted});
        if(settlement.text=="模拟中断") return finish(OutOfGame{OutOfGameScreen::SettlementInterrupted});
    }
    const auto& attack_range=read(TextAnchor::SelectedAttackRange);
    if(attack_range.text=="攻击范围" && attack_range.confidence>=.95)
        return finish(Rejected{RejectReason::SelectedOperator});
    // A dragged skill fires as soon as it is released over a valid target, with no confirmation step.
    const auto& target_prompt=read(TextAnchor::SkillTargetPrompt);
    if(target_prompt.confidence>=.9 && target_prompt.text.starts_with("请指向"))
        return finish(Rejected{RejectReason::SkillTargeting});

    const auto& activation=observations.covenant_activation;
    if(!activation.text.empty()) {
        append_text_evidence(evidence,"covenant_activation",activation);
        static const std::regex fraction(R"([0-9]+ */ *[0-9]+)");
        // The tier mark after 阶段 lowers the confidence of the whole line. These two
        // words name the panel by themselves; a bare fraction needs a surer read.
        const bool panel_word=activation.text.find("尚未激活")!=std::string::npos ||
            activation.text.find("阶段")!=std::string::npos;
        if((panel_word && activation.confidence>=.6) ||
           (activation.confidence>=.75 && std::regex_search(activation.text,fraction)))
            return finish(Special{SpecialView::CovenantOverlay});
    }
    const auto heading_view=[&](const char* reading_name,const TextObservation& skill) -> std::optional<SpecialView> {
        if(skill.text.empty()) return {};
        append_text_evidence(evidence,reading_name,skill);
        if(skill.confidence<.75) return {};
        // The layer count in the header of the covenant panel falls in the same crop.
        if(skill.text.starts_with("层数")) return SpecialView::CovenantOverlay;
        if(!heading_name(skill.text).empty()) return SpecialView::RoleSkillOverlay;
        return {};
    };
    const auto& rest_skill=observations.rest_role_skill;
    const auto& combat_skill=observations.combat_role_skill;
    if(const auto view=heading_view("role_skill_heading",rest_skill.text)) return finish(Special{*view});
    if(const auto view=heading_view("role_skill_heading_alternate",rest_skill.alternate)) return finish(Special{*view});
    if(const auto view=heading_view("combat_role_skill_heading",combat_skill.text)) return finish(Special{*view});
    if(const auto view=heading_view("combat_role_skill_heading_alternate",combat_skill.alternate)) return finish(Special{*view});
    for(const auto* skill : {&rest_skill,&combat_skill}) {
        if(skill->narrow.text.empty()) continue;
        append_text_evidence(evidence,"role_skill_heading_narrow",skill->narrow);
        // The narrow crop can cut off a description, so the wide read must hold the name and nothing else.
        if(skill->narrow.confidence>=.75 && heading_name(skill->narrow.text)==skill->text.text)
            return finish(Special{SpecialView::RoleSkillOverlay});
    }

    const auto& round=read(TextAnchor::RoundLabel);
    const auto& rest=read(TextAnchor::RestPhase);
    const auto& ready=read(TextAnchor::Ready);
    const auto& refresh=read(TextAnchor::Refresh);
    const auto& close=read(TextAnchor::ShopClose);
    evidence.push_back("round_label_bright_pixels="+std::to_string(observations.round_label_bright_pixels));
    // A choice page dims the whole rest screen but leaves its text readable.
    const bool rest_hud=round.text=="回合" && round.confidence>=.95 && rest.text=="休息一下" && rest.confidence>=.95 &&
        observations.round_label_bright_pixels>=40;
    if(rest_hud && ready.text=="准备就绪" && ready.confidence>=.95 && close.confidence>=.95 &&
       ((refresh.text=="刷新" && refresh.confidence>=.95 && close.text=="收起") || close.text=="展开"))
        return finish(OrdinaryRest{});

    const auto& escape=read(TextAnchor::CombatEscapeControl);
    const auto& view_control=read(TextAnchor::CombatViewControl);
    const auto& phase_animation=read(TextAnchor::CombatPhaseAnimation);
    const auto& flare=observations.transition_flare;
    evidence.push_back("transition_chevron_pixels="+std::to_string(observations.transition_chevron_pixels));
    const bool chevrons=observations.transition_chevron_pixels>=40 && !observations.countdown_present();
    // The rest caption is colored too, but it is not a combat transition.
    const auto& pill=observations.phase_pill;
    evidence.push_back("phase_pill_white="+std::to_string(pill.white)+";colored="+std::to_string(pill.colored));
    const bool animated_pill=pill.colored>=300 && pill.white<80 && rest.text!="休息一下";
    // Setup steps, reward choices and loading art can match the pixel checks but have no round label.
    const bool round_hud=round.text.starts_with("回");
    const bool combat_controls=escape.text=="ESC" && escape.confidence>=.95 &&
        view_control.text=="查看" && view_control.confidence>=.95;
    // Checked before the transitions: the bar fills the pill area with red.
    // It also covers the round box, so a clean round label means the red is something else.
    const bool round_visible=round.text=="回合" && round.confidence>=.95;
    if(observations.boss_bar_red_pixels>=150 && !round_visible) {
        evidence.push_back("boss_bar_red_pixels="+std::to_string(observations.boss_bar_red_pixels));
        if(!observations.countdown_present()) return finish(Rejected{RejectReason::CombatTransitionAnimation});
        if(combat_controls && visible_combat_structure(observations,evidence))
            return finish(BossCombat{});
        const auto& view_label=read(TextAnchor::BossViewLabel);
        if(escape.text=="ESC" && escape.confidence>=.95 && view_label.text=="全景" && view_label.confidence>=.95)
            return finish(BossCombat{.panorama=true});
        return finish(Rejected{RejectReason::InsufficientSupportedText});
    }
    if(round_hud && (flare.bloom>=50 || flare.max_bright_row>=40 || chevrons || animated_pill ||
       (phase_animation.confidence>=.9 && phase_animation.text.find("开始作战")!=std::string::npos)))
        return finish(Rejected{RejectReason::CombatTransitionAnimation});
    // The shop buttons are absent while the shop is collapsed and faint while it opens.
    // The funds pill stays, and the round banner and the enemy preview cover the playfield.
    if(rest_hud) {
        const auto& funds=observations.funds_layout;
        const int regions=observations.combat_structure.visible_regions;
        evidence.push_back("rest_funds_icon_pixels="+std::to_string(funds.yellow_icon_pixels)+
            ";outside_glyph="+(funds.outside_glyph ? "true" : "false")+
            ";glyph_runs="+std::to_string(funds.glyph_runs)+";visible_playfield_regions="+std::to_string(regions));
        // A sand map matches the icon color but spills over the pill; a dragged operator dims the pill.
        if(funds.yellow_icon_pixels>=550 && !funds.outside_glyph && readable_funds(observations) && regions==6) return finish(OrdinaryRest{});
    }
    if(round_visible && combat_controls &&
       visible_combat_structure(observations,evidence))
        return finish(OrdinaryCombat{});
    if(const auto& tab=read(TextAnchor::CustomSquadTab); tab.text=="自选编队" && tab.confidence>=.95)
        return finish(OutOfGame{OutOfGameScreen::CustomSquadOverview});
    if(const auto& slots=read(TextAnchor::CustomSquadSlotsTitle); slots.text=="选择自选编队" && slots.confidence>=.95)
        return finish(OutOfGame{OutOfGameScreen::CustomSquadSlots});
    if(const auto& hint=read(TextAnchor::CustomSquadOperatorsHint);
       hint.text.starts_with("可选择") && hint.text.ends_with("名干员加入作战编队") && hint.confidence>=.95)
        return finish(OutOfGame{OutOfGameScreen::CustomSquadOperators});
    return finish(Rejected{RejectReason::InsufficientSupportedText});
}

ParsedFields parse_fields(OrdinaryRest,const ScreenObservations& observations) {
    ParsedFields fields;
    fields.round=parse_round(observations,fields.evidence);
    fields.stage={Recognized<Stage>{Stage::Rest},FieldReason::StableRestPhaseText,
        observations.text_at(TextAnchor::RestPhase),observations.general_model};
    fields.remaining_time.reason=FieldReason::NoSupportedVisibleTimer;
    const auto& funds=append_text_evidence(fields.evidence,"funds",observations.funds_digits);
    const auto& layout_counts=observations.funds_layout;
    fields.evidence.push_back("funds_yellow_icon_pixels="+std::to_string(layout_counts.yellow_icon_pixels));
    fields.funds={Unknown{},FieldReason::UnreadableFunds,funds,observations.character_model};
    if(layout_counts.yellow_icon_pixels<funds_icon_min_pixels) fields.funds.reason=FieldReason::FundsIconNotSupported;
    else if(layout_counts.outside_glyph) fields.funds.reason=FieldReason::FundsGlyphOutsideInterior;
    else if(readable_funds(observations)) {
        fields.funds.result=Recognized<int>{std::stoi(funds.text)};
        fields.funds.reason=FieldReason::StableRestFundsText;
    }
    return fields;
}

namespace {
// Everything below the round box is the same in ordinary and boss combat.
ParsedFields parse_combat(const ScreenObservations& observations,Field<int> round,
                          const TextObservation& progress,const TextObservation& progress_characters,
                          std::vector<std::string> evidence) {
    ParsedFields fields;
    fields.evidence=std::move(evidence);
    fields.round=std::move(round);
    const auto& waiting=append_text_evidence(fields.evidence,text_anchor_name(TextAnchor::WaitingPhase),
        observations.text_at(TextAnchor::WaitingPhase));
    fields.stage={Unknown{},FieldReason::UnreadableEnemyProgress,progress,observations.general_model};
    const bool is_count=std::regex_match(progress.text,std::regex("[0-9]{1,3}/[0-9]{1,3}"));
    bool certain=progress.confidence>=.95;
    if(is_count && !certain) {
        // An uncertain count needs a certain reading of the same count from the character model.
        append_text_evidence(fields.evidence,"enemy_progress_characters",progress_characters);
        certain=progress_characters.text==progress.text && progress_characters.confidence>=.95;
        if(certain) {
            fields.stage.reading=progress_characters;
            fields.stage.model=observations.character_model;
        }
    }
    if(is_count && certain) {
        const auto slash=progress.text.find('/');
        if(std::stoi(progress.text.substr(0,slash))<std::stoi(progress.text.substr(slash+1))) {
            fields.stage.result=Recognized<Stage>{Stage::Combat};
            fields.stage.reason=FieldReason::UnfinishedEnemyProgressAnchors;
        } else fields.stage.reason=FieldReason::CompletedEnemyProgressWithoutPhaseAnchor;
    }
    if(waiting.text=="作战结束,等待队友完成作战" && waiting.confidence>=.95)
        fields.stage={Recognized<Stage>{Stage::Waiting},FieldReason::FinishedWaitingText,waiting,observations.general_model};

    const auto& timer=append_text_evidence(fields.evidence,"tv_timer_quad",observations.tv_timer);
    fields.evidence.push_back("countdown_green_pixels="+std::to_string(observations.countdown_green_pixels));
    if(observations.countdown_orange_pixels>0)
        fields.evidence.push_back("countdown_orange_pixels="+std::to_string(observations.countdown_orange_pixels));
    const auto& countdown=append_text_evidence(fields.evidence,"countdown_digits",observations.countdown_digits);
    if(observations.countdown_present()) {
        static const std::regex countdown_pattern("[0-9]{1,3}");
        fields.remaining_time={Unknown{},FieldReason::UnreadableCountdown,countdown,observations.character_model};
        if(countdown.confidence>=.95 && countdown.text.size()==observations.countdown_glyph_runs &&
           std::regex_match(countdown.text,countdown_pattern)) {
            fields.remaining_time.result=Recognized<int>{std::stoi(countdown.text)};
            fields.remaining_time.reason=FieldReason::CountdownDigits;
        }
        return fields;
    }
    fields.remaining_time={Unknown{},FieldReason::UnreadableTvTimer,timer,observations.character_model};
    if(std::regex_match(timer.text,std::regex("[0-9]{1,3}")) && timer.confidence>=.95) {
        fields.remaining_time.result=Recognized<int>{std::stoi(timer.text)};
        fields.remaining_time.reason=FieldReason::RectifiedTvSecondsText;
    }
    return fields;
}
}

ParsedFields parse_fields(OrdinaryCombat,const ScreenObservations& observations) {
    std::vector<std::string> evidence;
    auto round=parse_round(observations,evidence);
    // The same pill shows the phase text in rest and enemy progress in combat.
    return parse_combat(observations,std::move(round),observations.text_at(TextAnchor::RestPhase),
        observations.rest_phase_characters,std::move(evidence));
}

ParsedFields parse_fields(BossCombat,const ScreenObservations& observations) {
    std::vector<std::string> evidence;
    const auto& progress=append_text_evidence(evidence,text_anchor_name(TextAnchor::BossProgress),
        observations.text_at(TextAnchor::BossProgress));
    return parse_combat(observations,{Unknown{},FieldReason::RoundCoveredByBossBar,{},{}},progress,
        observations.boss_progress_characters,std::move(evidence));
}
}
