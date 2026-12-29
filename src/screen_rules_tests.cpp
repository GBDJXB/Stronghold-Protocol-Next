#include "stronghold/screen_rules.hpp"
#include <iostream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace stronghold {
namespace {
void check(bool condition,const char* message) {
    if(!condition) throw Error("test_failed",message);
}

template <class Actual,class Expected>
void check_equal(const Actual& actual,const Expected& expected,const char* message) {
    if(!(actual==expected)) throw Error("test_failed",message);
}

void check_text(const char* actual,const char* expected,const char* message) {
    if(std::string(actual)!=expected) throw Error("test_failed",message);
}

std::string text_evidence(const char* name,const TextObservation& reading) {
    return std::string(name)+"="+reading.text+";confidence="+std::to_string(reading.confidence);
}

// Nothing is read, and the HUD is at its normal brightness.
ScreenObservations blank_observations() {
    ScreenObservations observations;
    observations.round_label_bright_pixels=40;
    return observations;
}

void set(ScreenObservations& observations,TextAnchor anchor,std::string text,double confidence) {
    observations.text[static_cast<std::size_t>(anchor)]={std::move(text),confidence};
}

template <class T>
const T& classification(const ClassifiedScreen& screen,const char* message) {
    const auto result=std::get_if<T>(&screen.classification);
    if(!result) throw Error("test_failed",message);
    return *result;
}

ClassifiedScreen expect_rejected(const ScreenObservations& observations,RejectReason reason,
                                 const char* expected_name,const char* message) {
    const auto screen=classify(observations);
    const auto& rejected=classification<Rejected>(screen,message);
    check(rejected.reason==reason,message);
    check_text(reason_name(rejected.reason),expected_name,message);
    return screen;
}

template <class T>
const T& expect_recognized(const Field<T>& field,FieldReason reason,
                           const char* expected_reason,const char* message) {
    check(field.reason==reason,message);
    check_text(reason_name(field.reason),expected_reason,message);
    const auto recognized=std::get_if<Recognized<T>>(&field.result);
    if(!recognized) throw Error("test_failed",message);
    return recognized->value;
}

template <class T>
void expect_unknown(const Field<T>& field,FieldReason reason,
                    const char* expected_reason,const char* message) {
    check(field.reason==reason,message);
    check_text(reason_name(field.reason),expected_reason,message);
    check(std::holds_alternative<Unknown>(field.result),message);
}

void expect_rest_context(const ParsedFields& fields) {
    const auto stage=expect_recognized(fields.stage,FieldReason::StableRestPhaseText,
        "stable_rest_phase_text","Rest stage was not recognized");
    check(stage==Stage::Rest,"Rest stage was not recognized");
    check_text(name(stage),"rest","Rest stage output name changed");
    expect_unknown(fields.remaining_time,FieldReason::NoSupportedVisibleTimer,
        "no_supported_visible_timer","Rest timer did not remain unknown");
}
}

void run_screen_rules_tests() {
    {
        struct TextRejection {
            TextAnchor anchor;
            const char* text;
            double confidence;
            RejectReason reason;
            const char* name;
        };
        const TextRejection cases[]{
            {TextAnchor::LoadingFeedback,"正在提交反馈",.99,RejectReason::LoadingFeedback,"unsupported_loading_feedback"},
            {TextAnchor::LoadingReconnect,"等待重新连接中",.99,RejectReason::ReconnectOverlay,"unsupported_reconnect_overlay"},
            {TextAnchor::ResultOverlay,"作战结束，返回大厅",.9,RejectReason::ResultOverlay,"unsupported_result_overlay"},
            {TextAnchor::SelectedAttackRange,"攻击范围",.95,RejectReason::SelectedOperator,"unsupported_selected_operator"},
        };
        for(const auto& expected : cases) {
            auto observations=blank_observations();
            set(observations,expected.anchor,expected.text,expected.confidence);
            expect_rejected(observations,expected.reason,expected.name,"Text rejection classification changed");
        }

        auto bloom=blank_observations();
        set(bloom,TextAnchor::RoundLabel,"回合",.95);
        bloom.transition_flare.bloom=50;
        expect_rejected(bloom,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","Transition bloom was not rejected");
        auto bright_row=blank_observations();
        set(bright_row,TextAnchor::RoundLabel,"回合",.95);
        bright_row.transition_flare.max_bright_row=40;
        expect_rejected(bright_row,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","Transition bright row was not rejected");
        auto phase_text=blank_observations();
        set(phase_text,TextAnchor::RoundLabel,"回合",.95);
        set(phase_text,TextAnchor::CombatPhaseAnimation,"开始作战",.9);
        expect_rejected(phase_text,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","Transition phase text was not rejected");
        auto no_round_hud=bloom;
        set(no_round_hud,TextAnchor::RoundLabel,"R",.59);
        expect_rejected(no_round_hud,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A screen without the round label was called a combat transition");
        expect_rejected(blank_observations(),RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Blank observations were not rejected");
        std::cout << "recognition: screen rules rejected classifications passed\n";
    }

    {
        auto difficulty=blank_observations();
        set(difficulty,TextAnchor::DifficultyTitle,"请选择模拟难度",.95);
        set(difficulty,TextAnchor::DifficultyStart,"开始模拟",.95);
        const auto difficulty_screen=classify(difficulty);
        const auto& difficulty_out=classification<OutOfGame>(difficulty_screen,"Difficulty selection was not classified");
        check(difficulty_out.screen==OutOfGameScreen::DifficultySelection,"Difficulty selection subtype changed");
        check_text(reason_name(difficulty_out.screen),"difficulty_selection_text","Difficulty selection reason changed");

        auto protocol=blank_observations();
        set(protocol,TextAnchor::EntryDatabase,"协议数据库",.95);
        set(protocol,TextAnchor::EntryObjectives,"关键目标",.95);
        protocol.entry_bright_pixels=299;
        expect_rejected(protocol,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A protocol entry page fading to black was accepted");
        protocol.entry_bright_pixels=300;
        const auto protocol_screen=classify(protocol);
        const auto& protocol_out=classification<OutOfGame>(protocol_screen,"Protocol entry was not classified");
        check(protocol_out.screen==OutOfGameScreen::ProtocolEntry,"Protocol entry subtype changed");
        check_text(reason_name(protocol_out.screen),"protocol_entry_text_anchors","Protocol entry reason changed");

        auto menu=blank_observations();
        set(menu,TextAnchor::MainTerminal,"终端",.8);
        set(menu,TextAnchor::MainTeam,"编队",.9);
        const auto menu_screen=classify(menu);
        const auto& menu_out=classification<OutOfGame>(menu_screen,"Main menu was not classified");
        check(menu_out.screen==OutOfGameScreen::MainMenu,"Main menu subtype changed");
        check_text(reason_name(menu_out.screen),"main_menu_text_anchors","Main menu reason changed");

        auto settlement=blank_observations();
        set(settlement,TextAnchor::SettlementTitle,"模拟完成",.95);
        set(settlement,TextAnchor::SettlementLevel,"规程等级9",.9);
        check_text(reason_name(classification<OutOfGame>(classify(settlement),"Completed settlement was not classified").screen),
            "match_settlement_completed","Completed settlement reason changed");
        set(settlement,TextAnchor::SettlementTitle,"模拟中断",.95);
        check_text(reason_name(classification<OutOfGame>(classify(settlement),"Interrupted settlement was not classified").screen),
            "match_settlement_interrupted","Interrupted settlement reason changed");
        auto banner=settlement;
        set(banner,TextAnchor::ResultOverlay,"作战结束",.95);
        expect_rejected(banner,RejectReason::ResultOverlay,
            "unsupported_result_overlay","A round result banner ended the match");
        set(settlement,TextAnchor::SettlementTitle,"模拟中断",.949);
        expect_rejected(settlement,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A settlement title that is fading in was accepted");
        set(settlement,TextAnchor::SettlementTitle,"模拟中断",.95);
        set(settlement,TextAnchor::SettlementLevel,"",0);
        expect_rejected(settlement,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A settlement title without the level label was accepted");
        const auto check_squad_page=[](TextAnchor anchor,const char* text,const char* reason) {
            auto page=blank_observations();
            set(page,anchor,text,.95);
            check_text(reason_name(classification<OutOfGame>(classify(page),"A custom squad page was not classified").screen),
                reason,"Custom squad page reason changed");
            set(page,anchor,text,.949);
            expect_rejected(page,RejectReason::InsufficientSupportedText,
                "insufficient_supported_text","An unsure custom squad page was accepted");
            set(page,anchor,text,.95);
            set(page,TextAnchor::LoadingFeedback,"正在提交反馈至神经",.9);
            expect_rejected(page,RejectReason::LoadingFeedback,
                "unsupported_loading_feedback","A custom squad page under loading feedback was accepted");
        };
        check_squad_page(TextAnchor::CustomSquadTab,"自选编队","custom_squad_overview");
        check_squad_page(TextAnchor::CustomSquadSlotsTitle,"选择自选编队","custom_squad_slots");
        check_squad_page(TextAnchor::CustomSquadOperatorsHint,"可选择6名干员加入作战编队","custom_squad_operators");
        std::cout << "recognition: screen rules out-of-game classifications passed\n";
    }

    {
        auto information=blank_observations();
        set(information,TextAnchor::InformationLeader,"敌方领袖",.99);
        set(information,TextAnchor::InformationTrainingFirst,"特训敌人·飞行",.98);
        set(information,TextAnchor::InformationTrainingSecond,"特训敌人·频次",.97);
        expect_rejected(information,RejectReason::InformationPage,"unsupported_information_page",
            "Pinned information sidebar did not reject a scrolled page");

        auto rest=blank_observations();
        set(rest,TextAnchor::RoundLabel,"回合",.98);
        set(rest,TextAnchor::RestPhase,"休息一下",.98);
        set(rest,TextAnchor::Ready,"准备就绪",.98);
        set(rest,TextAnchor::ShopClose,"展开",.98);
        classification<OrdinaryRest>(classify(rest),"Uncovered rest was not recognized");

        const auto expect_special=[](const ScreenObservations& observations,SpecialView view,
                                     const char* view_name,const char* reason) {
            const auto screen=classify(observations);
            const auto& special=classification<Special>(screen,"Popup was not classified");
            check(special.view==view,"Popup subtype changed");
            check_text(name(special.view),view_name,"Popup view name changed");
            check_text(reason_name(special.view),reason,"Popup reason changed");
        };
        auto covenant=rest;
        covenant.covenant_activation={"2/2",.96};
        expect_special(covenant,SpecialView::CovenantOverlay,"covenant_overlay","covenant_panel_activation");
        covenant.covenant_activation={"阶段I",.96};
        expect_special(covenant,SpecialView::CovenantOverlay,"covenant_overlay","covenant_panel_activation");
        covenant.covenant_activation={"阶段ⅡI中",.6};
        expect_special(covenant,SpecialView::CovenantOverlay,"covenant_overlay","covenant_panel_activation");
        covenant.covenant_activation={"阶段ⅡI中",.599};
        classification<OrdinaryRest>(classify(covenant),"An unsure panel word was taken for a covenant popup");
        covenant.covenant_activation={"2/2",.749};
        classification<OrdinaryRest>(classify(covenant),"An unsure fraction was taken for a covenant popup");
        covenant.covenant_activation={};
        covenant.rest_role_skill.text={"层数49",.75};
        expect_special(covenant,SpecialView::CovenantOverlay,"covenant_overlay","covenant_panel_activation");
        covenant.rest_role_skill.text={"层数49",.749};
        classification<OrdinaryRest>(classify(covenant),"An unsure layer count was taken for a covenant popup");

        auto targeting=rest;
        set(targeting,TextAnchor::SkillTargetPrompt,"请指向战场或整备区的干员",.9);
        expect_rejected(targeting,RejectReason::SkillTargeting,"unsupported_skill_targeting",
            "Rest with a dragged skill awaiting its target was accepted");
        set(targeting,TextAnchor::SkillTargetPrompt,"请指向战场或整备区的干员",.89);
        classification<OrdinaryRest>(classify(targeting),"An unsure target prompt rejected ordinary rest");

        auto role_skill=rest;
        role_skill.rest_role_skill={.text={"技能",.99},.alternate={"【技能】",.96},.narrow={}};
        expect_special(role_skill,SpecialView::RoleSkillOverlay,"role_skill_overlay","role_skill_panel_heading");
        role_skill.rest_role_skill.alternate={"【斥退】战斗经过较",.92};
        classification<OrdinaryRest>(classify(role_skill),"An enemy preview bullet was taken for a role skill heading");
        role_skill.rest_role_skill.alternate={};
        classification<OrdinaryRest>(classify(role_skill),"Unbracketed text obscured ordinary rest");
        role_skill.rest_role_skill.narrow={"【技能】",.75};
        expect_special(role_skill,SpecialView::RoleSkillOverlay,"role_skill_overlay","role_skill_panel_heading");
        role_skill.rest_role_skill.narrow={"【技能】",.749};
        classification<OrdinaryRest>(classify(role_skill),"An unsure narrow heading obscured ordinary rest");
        role_skill.rest_role_skill={.text={"技能战斗经过",.99},.alternate={},.narrow={"【技能】",.99}};
        classification<OrdinaryRest>(classify(role_skill),"A description cut off by the narrow crop was taken for a heading");

        auto result=blank_observations();
        set(result,TextAnchor::ResultOverlay,"作战结束",.8);
        set(result,TextAnchor::ResultSubtitle,"完美作战",.8);
        expect_rejected(result,RejectReason::ResultOverlay,"unsupported_result_overlay",
            "Full result overlay was not rejected");
        auto result_title=blank_observations();
        set(result_title,TextAnchor::ResultOverlay,"作战结束",.8);
        expect_rejected(result_title,RejectReason::ResultOverlay,"unsupported_result_overlay",
            "Result title was not rejected");
        auto result_subtitle=blank_observations();
        set(result_subtitle,TextAnchor::ResultSubtitle,"完美作战",.8);
        expect_rejected(result_subtitle,RejectReason::ResultOverlay,"unsupported_result_overlay",
            "Result subtitle was not rejected");
        std::cout << "recognition: screen rules special classifications passed\n";
    }

    {
        auto collapsed=blank_observations();
        set(collapsed,TextAnchor::RoundLabel,"回合",.95);
        set(collapsed,TextAnchor::RestPhase,"休息一下",.95);
        set(collapsed,TextAnchor::Ready,"准备就绪",.95);
        set(collapsed,TextAnchor::ShopClose,"展开",.95);
        classification<OrdinaryRest>(classify(collapsed),"Collapsed rest was not classified");
        check_text(reason_name(OrdinaryReason::RestAnchors),"stable_rest_text_anchors","Rest reason changed");

        auto expanded=blank_observations();
        set(expanded,TextAnchor::RoundLabel,"回合",.95);
        set(expanded,TextAnchor::RestPhase,"休息一下",.95);
        set(expanded,TextAnchor::Ready,"准备就绪",.95);
        set(expanded,TextAnchor::Refresh,"刷新",.95);
        set(expanded,TextAnchor::ShopClose,"收起",.95);
        classification<OrdinaryRest>(classify(expanded),"Expanded rest was not classified");

        auto bare=blank_observations();
        set(bare,TextAnchor::RoundLabel,"回合",.95);
        set(bare,TextAnchor::RestPhase,"休息一下",.95);
        bare.funds_layout={550,false,1};
        bare.funds_digits={"8",.95};
        bare.combat_structure.visible_regions=6;
        classification<OrdinaryRest>(classify(bare),"Rest without readable shop buttons was not classified");
        auto covered=bare;
        covered.combat_structure.visible_regions=5;
        expect_rejected(covered,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A banner over the playfield passed as ordinary rest");
        auto no_pill=bare;
        no_pill.funds_layout.yellow_icon_pixels=549;
        expect_rejected(no_pill,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Rest text with a dimmed funds pill passed as ordinary rest");
        auto no_amount=bare;
        no_amount.funds_layout.glyph_runs=0;
        expect_rejected(no_amount,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A funds pill without an amount passed as ordinary rest");
        auto speck=bare;
        speck.funds_digits={"",0};
        expect_rejected(speck,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A funds pill with an unreadable amount passed as ordinary rest");
        auto sand=bare;
        sand.funds_layout.outside_glyph=true;
        expect_rejected(sand,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A map the color of the funds icon passed as ordinary rest");
        auto leaving=bare;
        leaving.transition_chevron_pixels=40;
        expect_rejected(leaving,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","The exit from rest passed as ordinary rest");

        for(auto dimmed : {collapsed,expanded,bare}) {
            dimmed.round_label_bright_pixels=39;
            expect_rejected(dimmed,RejectReason::InsufficientSupportedText,
                "insufficient_supported_text","Rest dimmed by a choice page passed as ordinary rest");
        }

        auto combat=blank_observations();
        set(combat,TextAnchor::RoundLabel,"回合",.95);
        set(combat,TextAnchor::CombatEscapeControl,"ESC",.95);
        set(combat,TextAnchor::CombatViewControl,"查看",.95);
        combat.combat_structure={3000,250,48,6};
        const auto combat_screen=classify(combat);
        classification<OrdinaryCombat>(combat_screen,"Threshold combat was not classified");
        auto combat_skill=combat;
        combat_skill.combat_role_skill.text={"【技能】",.75};
        check(classification<Special>(classify(combat_skill),"The role skill panel in combat was not classified").view==
            SpecialView::RoleSkillOverlay,"The role skill panel in combat got another view");
        check_text(reason_name(OrdinaryReason::CombatStructure),
            "reviewed_combat_control_and_playfield_structure","Combat reason changed");

        auto below=combat;
        below.combat_structure={3000,250,48,5};
        expect_rejected(below,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Combat below structure threshold was accepted");

        auto dark=combat;
        dark.countdown_green_pixels=250;
        dark.combat_structure={3000,250,48,4,2};
        classification<OrdinaryCombat>(classify(dark),"Combat on a dark map with a countdown was rejected");
        auto banner=dark;
        banner.countdown_green_pixels=249;
        expect_rejected(banner,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A dark playfield without a countdown was accepted");
        auto last_seconds=banner;
        last_seconds.countdown_orange_pixels=250;
        classification<OrdinaryCombat>(classify(last_seconds),"Combat with an orange countdown was rejected");
        last_seconds.countdown_orange_pixels=249;
        expect_rejected(last_seconds,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A few orange pixels were taken for a countdown");
        auto black=dark;
        black.combat_structure={3000,250,48,5,0};
        expect_rejected(black,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A black playfield region was accepted because of the countdown");
        auto dimmed=dark;
        dimmed.combat_structure={3000,250,48,3,3};
        expect_rejected(dimmed,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","A mostly dark playfield was accepted because of the countdown");
        std::cout << "recognition: screen rules ordinary classifications passed\n";
    }

    {
        auto accepted=blank_observations();
        set(accepted,TextAnchor::DifficultyTitle,"请选择模拟难度",.95);
        set(accepted,TextAnchor::DifficultyStart,"开始模拟",.95);
        classification<OutOfGame>(classify(accepted),"0.95 anchor threshold was not accepted");

        auto below_95=blank_observations();
        set(below_95,TextAnchor::DifficultyTitle,"请选择模拟难度",.9499);
        set(below_95,TextAnchor::DifficultyStart,"开始模拟",.95);
        expect_rejected(below_95,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","0.9499 anchor threshold was accepted");

        auto menu=blank_observations();
        set(menu,TextAnchor::MainTerminal,"终端",.8);
        set(menu,TextAnchor::MainTeam,"编队",.9);
        classification<OutOfGame>(classify(menu),"Main-menu threshold pair was not accepted");

        auto low_terminal=menu;
        low_terminal.text[static_cast<std::size_t>(TextAnchor::MainTerminal)].confidence=.7999;
        expect_rejected(low_terminal,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Main-menu 0.8 threshold was not enforced");

        auto low_team=menu;
        low_team.text[static_cast<std::size_t>(TextAnchor::MainTeam)].confidence=.8999;
        expect_rejected(low_team,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Main-menu 0.9 threshold was not enforced");
        std::cout << "recognition: screen rules classification thresholds passed\n";
    }

    {
        auto loading=blank_observations();
        set(loading,TextAnchor::LoadingFeedback,"正在提交反馈",.99);
        const auto loading_result=expect_rejected(loading,RejectReason::LoadingFeedback,
            "unsupported_loading_feedback","Loading evidence fixture changed");
        check(loading_result.evidence.size()==1,"Loading rejection evidence was not truncated");
        check_equal(loading_result.evidence.front(),
            "loading_feedback=正在提交反馈;confidence="+std::to_string(.99),
            "Loading rejection evidence format changed");

        auto combat=blank_observations();
        set(combat,TextAnchor::RoundLabel,"回合",.95);
        set(combat,TextAnchor::CombatEscapeControl,"ESC",.95);
        set(combat,TextAnchor::CombatViewControl,"查看",.95);
        combat.combat_structure={3000,250,48,6};
        combat.transition_chevron_pixels=39;
        const auto combat_result=classify(combat);
        classification<OrdinaryCombat>(combat_result,"Subthreshold chevrons rejected ordinary combat");
        const std::string structure_line=
            "combat_structure_return_red=3000;counter_white=250;view_ring=48;visible_playfield_regions=6";
        bool structure_found=false;
        for(const auto& line : combat_result.evidence)
            if(line==structure_line) structure_found=true;
        check(structure_found,"Combat structure evidence missing after control pass");

        auto chevrons=combat;
        chevrons.transition_chevron_pixels=40;
        chevrons.countdown_green_pixels=249;
        const auto transition=expect_rejected(chevrons,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","Chevrons at threshold passed as ordinary combat");
        check_equal(transition.evidence[transition.evidence.size()-2],"transition_chevron_pixels=40",
            "Chevron evidence missing from transition rejection");
        chevrons.countdown_green_pixels=250;
        classification<OrdinaryCombat>(classify(chevrons),"Chevrons overrode visible countdown digits");

        auto animated=combat;
        animated.phase_pill={79,300};
        const auto animated_result=expect_rejected(animated,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","An animated status pill passed as ordinary combat");
        check_equal(animated_result.evidence.back(),"phase_pill_white=79;colored=300",
            "Status pill evidence missing from transition rejection");
        animated.countdown_green_pixels=250;
        expect_rejected(animated,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","A visible countdown hid the animated status pill");
        animated.phase_pill={80,300};
        classification<OrdinaryCombat>(classify(animated),"A pill with a white total was taken for an animation");
        animated.phase_pill={0,299};
        classification<OrdinaryCombat>(classify(animated),"An unreadable pill rejected ordinary combat");

        auto boss=blank_observations();
        set(boss,TextAnchor::CombatEscapeControl,"ESC",.95);
        set(boss,TextAnchor::CombatViewControl,"查看",.95);
        set(boss,TextAnchor::BossProgress,"8/15",.95);
        boss.phase_pill={0,900};
        boss.combat_structure={3000,250,48,6};
        boss.countdown_green_pixels=250;
        boss.countdown_glyph_runs=2;
        boss.countdown_digits={"96",.95};
        boss.boss_bar_red_pixels=149;
        check(!std::holds_alternative<BossCombat>(classify(boss).classification),"A few red pixels were taken for a boss bar");
        boss.boss_bar_red_pixels=150;
        classification<BossCombat>(classify(boss),"Boss combat was not classified");
        const auto boss_fields=parse_fields(BossCombat{},boss);
        expect_unknown(boss_fields.round,FieldReason::RoundCoveredByBossBar,
            "round_covered_by_boss_bar","The boss bar covers the round box, yet a round was reported");
        check(expect_recognized(boss_fields.stage,FieldReason::UnfinishedEnemyProgressAnchors,
            "unfinished_enemy_progress_anchors","Boss combat stage was not recognized")==Stage::Combat,
            "Boss combat stage changed");
        check(expect_recognized(boss_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Boss combat countdown was not recognized")==96,"Boss combat countdown changed");
        auto panorama=boss;
        set(panorama,TextAnchor::CombatViewControl,"",0);
        panorama.combat_structure={};
        set(panorama,TextAnchor::BossViewLabel,"全景",.95);
        check(classification<BossCombat>(classify(panorama),"The boss panorama view was not classified as combat").panorama,
            "The boss panorama view was reported as the own-field view");
        check(!classification<BossCombat>(classify(boss),"Boss combat was not classified").panorama,
            "The own-field boss view was reported as the panorama");
        set(panorama,TextAnchor::BossViewLabel,"自己",.95);
        expect_rejected(panorama,RejectReason::InsufficientSupportedText,"insufficient_supported_text",
            "A boss view without the deployment HUD or the panorama label was accepted");
        set(panorama,TextAnchor::BossViewLabel,"全景",.95);
        set(panorama,TextAnchor::CombatEscapeControl,"",0);
        expect_rejected(panorama,RejectReason::InsufficientSupportedText,"insufficient_supported_text",
            "A panorama label without ESC was accepted");
        auto red_map=boss;
        set(red_map,TextAnchor::RoundLabel,"回合",.95);
        red_map.phase_pill={};
        classification<OrdinaryCombat>(classify(red_map),"A readable round label was ignored because of red pixels near it");
        red_map.countdown_green_pixels=0;
        classification<OrdinaryCombat>(classify(red_map),"Combat without the green countdown was rejected because of red pixels");
        auto boss_start=boss;
        boss_start.countdown_green_pixels=249;
        expect_rejected(boss_start,RejectReason::CombatTransitionAnimation,
            "unsupported_combat_transition_animation","The boss entrance passed as boss combat");
        boss_start.countdown_orange_pixels=250;
        classification<BossCombat>(classify(boss_start),"Boss combat with an orange countdown was rejected");
        auto covered_boss=boss;
        covered_boss.combat_structure.visible_regions=5;
        expect_rejected(covered_boss,RejectReason::InsufficientSupportedText,
            "insufficient_supported_text","Boss combat under a panel was accepted");
        auto boss_result=boss;
        set(boss_result,TextAnchor::ResultOverlay,"作战结束",.95);
        expect_rejected(boss_result,RejectReason::ResultOverlay,
            "unsupported_result_overlay","The boss result passed as boss combat");

        auto missing_control=combat;
        set(missing_control,TextAnchor::CombatViewControl,"",0);
        const auto missing_result=classify(missing_control);
        for(const auto& line : missing_result.evidence)
            check(line!=structure_line,"Combat structure evidence appeared before control pass");
        std::cout << "recognition: screen rules classification evidence passed\n";
    }

    {
        auto combat=blank_observations();
        for(std::size_t index=0;index<combat.text.size();++index)
            combat.text[index]={"unused_combat_"+std::to_string(index),.25};
        set(combat,TextAnchor::RoundLabel,"回合",.95);
        set(combat,TextAnchor::CombatEscapeControl,"ESC",.95);
        set(combat,TextAnchor::CombatViewControl,"查看",.95);
        set(combat,TextAnchor::RestPhase,"1/6",.95);
        combat.combat_structure={3000,250,48,6};
        combat.tv_timer={"37",.99};
        const auto combat_screen=classify(combat);
        classification<OrdinaryCombat>(combat_screen,"Combat evidence fixture changed");
        const auto combat_fields=parse_fields(OrdinaryCombat{},combat);
        auto combat_evidence=combat_screen.evidence;
        combat_evidence.insert(combat_evidence.end(),combat_fields.evidence.begin(),combat_fields.evidence.end());
        const std::vector<std::string> expected_combat_evidence{
            text_evidence("loading_feedback",combat.text_at(TextAnchor::LoadingFeedback)),
            text_evidence("loading_reconnect",combat.text_at(TextAnchor::LoadingReconnect)),
            text_evidence("difficulty_title",combat.text_at(TextAnchor::DifficultyTitle)),
            text_evidence("difficulty_start",combat.text_at(TextAnchor::DifficultyStart)),
            text_evidence("entry_database",combat.text_at(TextAnchor::EntryDatabase)),
            text_evidence("entry_objectives",combat.text_at(TextAnchor::EntryObjectives)),
            text_evidence("main_terminal",combat.text_at(TextAnchor::MainTerminal)),
            text_evidence("main_team",combat.text_at(TextAnchor::MainTeam)),
            text_evidence("information_leader",combat.text_at(TextAnchor::InformationLeader)),
            text_evidence("information_training_first",combat.text_at(TextAnchor::InformationTrainingFirst)),
            text_evidence("information_training_second",combat.text_at(TextAnchor::InformationTrainingSecond)),
            text_evidence("result_overlay",combat.text_at(TextAnchor::ResultOverlay)),
            text_evidence("result_subtitle",combat.text_at(TextAnchor::ResultSubtitle)),
            text_evidence("settlement_title",combat.text_at(TextAnchor::SettlementTitle)),
            text_evidence("settlement_level",combat.text_at(TextAnchor::SettlementLevel)),
            text_evidence("selected_attack_range",combat.text_at(TextAnchor::SelectedAttackRange)),
            text_evidence("skill_target_prompt",combat.text_at(TextAnchor::SkillTargetPrompt)),
            text_evidence("round_label",combat.text_at(TextAnchor::RoundLabel)),
            text_evidence("rest_phase",combat.text_at(TextAnchor::RestPhase)),
            text_evidence("ready",combat.text_at(TextAnchor::Ready)),
            text_evidence("refresh",combat.text_at(TextAnchor::Refresh)),
            text_evidence("shop_close",combat.text_at(TextAnchor::ShopClose)),
            "round_label_bright_pixels=40",
            text_evidence("combat_escape_control",combat.text_at(TextAnchor::CombatEscapeControl)),
            text_evidence("combat_view_control",combat.text_at(TextAnchor::CombatViewControl)),
            text_evidence("combat_phase_animation",combat.text_at(TextAnchor::CombatPhaseAnimation)),
            "transition_chevron_pixels=0",
            "phase_pill_white=0;colored=0",
            "combat_structure_return_red=3000;counter_white=250;view_ring=48;visible_playfield_regions=6",
            text_evidence("round",combat.round_digits),
            text_evidence("waiting_phase",combat.text_at(TextAnchor::WaitingPhase)),
            text_evidence("tv_timer_quad",combat.tv_timer),
            "countdown_green_pixels=0",
            text_evidence("countdown_digits",combat.countdown_digits)
        };
        check_equal(combat_evidence,expected_combat_evidence,"Combat evidence order changed");

        auto rest=blank_observations();
        for(std::size_t index=0;index<rest.text.size();++index)
            rest.text[index]={"unused_rest_"+std::to_string(index),.25};
        set(rest,TextAnchor::RoundLabel,"回合",.95);
        set(rest,TextAnchor::RestPhase,"休息一下",.95);
        set(rest,TextAnchor::Ready,"准备就绪",.95);
        set(rest,TextAnchor::Refresh,"刷新",.95);
        set(rest,TextAnchor::ShopClose,"收起",.95);
        rest.transition_chevron_pixels=40;
        rest.funds_digits={"7",.99};
        rest.funds_layout={200,false,1};
        const auto rest_screen=classify(rest);
        classification<OrdinaryRest>(rest_screen,"Rest evidence fixture changed");
        const auto rest_fields=parse_fields(OrdinaryRest{},rest);
        auto rest_evidence=rest_screen.evidence;
        rest_evidence.insert(rest_evidence.end(),rest_fields.evidence.begin(),rest_fields.evidence.end());
        const std::vector<std::string> expected_rest_evidence{
            text_evidence("loading_feedback",rest.text_at(TextAnchor::LoadingFeedback)),
            text_evidence("loading_reconnect",rest.text_at(TextAnchor::LoadingReconnect)),
            text_evidence("difficulty_title",rest.text_at(TextAnchor::DifficultyTitle)),
            text_evidence("difficulty_start",rest.text_at(TextAnchor::DifficultyStart)),
            text_evidence("entry_database",rest.text_at(TextAnchor::EntryDatabase)),
            text_evidence("entry_objectives",rest.text_at(TextAnchor::EntryObjectives)),
            text_evidence("main_terminal",rest.text_at(TextAnchor::MainTerminal)),
            text_evidence("main_team",rest.text_at(TextAnchor::MainTeam)),
            text_evidence("information_leader",rest.text_at(TextAnchor::InformationLeader)),
            text_evidence("information_training_first",rest.text_at(TextAnchor::InformationTrainingFirst)),
            text_evidence("information_training_second",rest.text_at(TextAnchor::InformationTrainingSecond)),
            text_evidence("result_overlay",rest.text_at(TextAnchor::ResultOverlay)),
            text_evidence("result_subtitle",rest.text_at(TextAnchor::ResultSubtitle)),
            text_evidence("settlement_title",rest.text_at(TextAnchor::SettlementTitle)),
            text_evidence("settlement_level",rest.text_at(TextAnchor::SettlementLevel)),
            text_evidence("selected_attack_range",rest.text_at(TextAnchor::SelectedAttackRange)),
            text_evidence("skill_target_prompt",rest.text_at(TextAnchor::SkillTargetPrompt)),
            text_evidence("round_label",rest.text_at(TextAnchor::RoundLabel)),
            text_evidence("rest_phase",rest.text_at(TextAnchor::RestPhase)),
            text_evidence("ready",rest.text_at(TextAnchor::Ready)),
            text_evidence("refresh",rest.text_at(TextAnchor::Refresh)),
            text_evidence("shop_close",rest.text_at(TextAnchor::ShopClose)),
            "round_label_bright_pixels=40",
            text_evidence("round",rest.round_digits),
            text_evidence("funds",rest.funds_digits),
            "funds_yellow_icon_pixels=200"
        };
        check_equal(rest_evidence,expected_rest_evidence,"Expanded rest evidence order changed");
        std::cout << "recognition: screen rules evidence order passed\n";
    }

    {
        auto observations=blank_observations();
        observations.character_model={"round_model","round_dictionary"};
        observations.round_digits={"1",.95};
        const auto rest=parse_fields(OrdinaryRest{},observations);
        check_equal(expect_recognized(rest.round,FieldReason::RoundBoxDigits,
            "round_box_digits","Readable rest round was not recognized"),1,"Rest round value changed");
        check_equal(rest.round.reading.confidence,.95,"Round confidence changed");
        check_equal(rest.round.model.model_sha256,observations.character_model.model_sha256,"Round model changed");
        check_equal(rest.round.model.dictionary_sha256,observations.character_model.dictionary_sha256,
            "Round dictionary changed");

        observations.round_digits={"30",.99};
        const auto combat=parse_fields(OrdinaryCombat{},observations);
        check_equal(expect_recognized(combat.round,FieldReason::RoundBoxDigits,
            "round_box_digits","Readable combat round was not recognized"),30,"Combat round value changed");

        for(const auto& unreadable : {TextObservation{"?",.99},TextObservation{"123",.99},
                                      TextObservation{"0",.99},TextObservation{"31",.99},
                                      TextObservation{"1",.94}}) {
            observations.round_digits=unreadable;
            expect_unknown(parse_fields(OrdinaryRest{},observations).round,
                FieldReason::UnreadableRound,"unreadable_round","Invalid rest round was recognized");
            expect_unknown(parse_fields(OrdinaryCombat{},observations).round,
                FieldReason::UnreadableRound,"unreadable_round","Invalid combat round was recognized");
        }
        observations.round_digits={"4",.888806};
        observations.round_digits_inner={"4",.95};
        const auto confirmed=parse_fields(OrdinaryRest{},observations);
        check_equal(expect_recognized(confirmed.round,FieldReason::RoundBoxDigits,
            "round_box_digits","Confirmed round was not recognized"),4,"Confirmed round value changed");
        check_equal(confirmed.round.reading.confidence,.95,"Confirmed round confidence changed");
        for(const auto& inner : {TextObservation{"4",.94},TextObservation{"14",.99},TextObservation{}}) {
            observations.round_digits_inner=inner;
            expect_unknown(parse_fields(OrdinaryRest{},observations).round,
                FieldReason::UnreadableRound,"unreadable_round","Unconfirmed round was recognized");
        }
        observations.round_digits_inner={};
        observations.round_digits={"??",.949428};
        expect_unknown(parse_fields(OrdinaryRest{},observations).round,FieldReason::RoundHiddenQuestionMarks,
            "round_hidden_question_marks","Hidden round was not reported as hidden");
        observations.round_digits={"??",.89};
        expect_unknown(parse_fields(OrdinaryRest{},observations).round,
            FieldReason::UnreadableRound,"unreadable_round","Uncertain question marks were reported as a hidden round");
        std::cout << "recognition: screen rules round passed\n";
    }

    {
        auto expanded=blank_observations();
        set(expanded,TextAnchor::RestPhase,"休息一下",.99);

        auto missing_icon=expanded;
        missing_icon.funds_digits={"7",.99};
        missing_icon.funds_layout={199,false,1};
        const auto missing_icon_fields=parse_fields(OrdinaryRest{},missing_icon);
        expect_rest_context(missing_icon_fields);
        expect_unknown(missing_icon_fields.funds,FieldReason::FundsIconNotSupported,
            "funds_icon_not_supported","Funds icon threshold changed");

        auto outside_glyph=expanded;
        outside_glyph.funds_digits={"7",.99};
        outside_glyph.funds_layout={200,true,1};
        const auto outside_glyph_fields=parse_fields(OrdinaryRest{},outside_glyph);
        expect_rest_context(outside_glyph_fields);
        expect_unknown(outside_glyph_fields.funds,FieldReason::FundsGlyphOutsideInterior,
            "funds_glyph_outside_interior","Funds extent guard changed");

        auto two_digits=expanded;
        two_digits.funds_digits={"12",.95};
        two_digits.funds_layout={200,false,2};
        const auto two_digit_fields=parse_fields(OrdinaryRest{},two_digits);
        expect_rest_context(two_digit_fields);
        const auto two_digit_funds=expect_recognized(two_digit_fields.funds,FieldReason::StableRestFundsText,
            "stable_rest_funds_text","Two-digit funds were not recognized");
        check(two_digit_funds==12,"Two-digit funds value changed");

        auto three_digits=expanded;
        three_digits.funds_digits={"123",.99};
        three_digits.funds_layout={200,false,3};
        expect_unknown(parse_fields(OrdinaryRest{},three_digits).funds,FieldReason::UnreadableFunds,
            "unreadable_funds","Three-digit funds were accepted");

        auto low_confidence=two_digits;
        low_confidence.funds_digits.confidence=.949;
        expect_unknown(parse_fields(OrdinaryRest{},low_confidence).funds,FieldReason::UnreadableFunds,
            "unreadable_funds","Low-confidence funds were accepted");

        auto partial_read=two_digits;
        partial_read.funds_digits={"1",.99};
        expect_unknown(parse_fields(OrdinaryRest{},partial_read).funds,FieldReason::UnreadableFunds,
            "unreadable_funds","Funds with a missing OCR glyph were accepted");

        auto single_digit=expanded;
        single_digit.funds_digits={"7",.99};
        single_digit.funds_layout={200,false,1};
        const auto single_digit_fields=parse_fields(OrdinaryRest{},single_digit);
        expect_rest_context(single_digit_fields);
        const auto funds=expect_recognized(single_digit_fields.funds,FieldReason::StableRestFundsText,
            "stable_rest_funds_text","Single-digit funds were not recognized");
        check(funds==7,"Single-digit funds value changed");
        std::cout << "recognition: screen rules rest fields passed\n";
    }

    {
        const auto base=[]{
            auto observations=blank_observations();
            set(observations,TextAnchor::WaitingPhase,"",0);
            return observations;
        }();

        const auto unreadable_fields=parse_fields(OrdinaryCombat{},base);
        expect_unknown(unreadable_fields.stage,FieldReason::UnreadableEnemyProgress,
            "unreadable_enemy_progress","Unreadable enemy progress was recognized");
        expect_unknown(unreadable_fields.remaining_time,FieldReason::UnreadableTvTimer,
            "unreadable_tv_timer","Empty timer was recognized");

        auto active=base;
        set(active,TextAnchor::RestPhase,"1/6",.99);
        const auto active_fields=parse_fields(OrdinaryCombat{},active);
        const auto active_stage=expect_recognized(active_fields.stage,FieldReason::UnfinishedEnemyProgressAnchors,
            "unfinished_enemy_progress_anchors","Unfinished enemy progress was not combat");
        check(active_stage==Stage::Combat,"Unfinished enemy progress stage changed");
        check_text(name(active_stage),"combat","Combat stage output name changed");

        // The general model reads this clear count at .945.
        auto uncertain=base;
        uncertain.character_model={"character-model","character-dictionary"};
        set(uncertain,TextAnchor::RestPhase,"0/10",.944984);
        uncertain.rest_phase_characters={"0/10",.95};
        const auto confirmed=parse_fields(OrdinaryCombat{},uncertain).stage;
        check(expect_recognized(confirmed,FieldReason::UnfinishedEnemyProgressAnchors,
            "unfinished_enemy_progress_anchors","Confirmed enemy progress was not combat")==Stage::Combat,
            "Confirmed enemy progress stage changed");
        check_text(confirmed.reading.text.c_str(),"0/10","Confirmed enemy progress text changed");
        check_equal(confirmed.reading.confidence,.95,"Confirmed enemy progress confidence changed");
        check_text(confirmed.model.model_sha256.c_str(),"character-model","Confirmed enemy progress names the wrong model");
        for(const auto& second : {TextObservation{"0/10",.94},TextObservation{"0/16",.99},TextObservation{}}) {
            uncertain.rest_phase_characters=second;
            expect_unknown(parse_fields(OrdinaryCombat{},uncertain).stage,FieldReason::UnreadableEnemyProgress,
                "unreadable_enemy_progress","Unconfirmed enemy progress was recognized");
        }
        set(uncertain,TextAnchor::RestPhase,"6/6",.9);
        uncertain.rest_phase_characters={"6/6",.99};
        expect_unknown(parse_fields(OrdinaryCombat{},uncertain).stage,FieldReason::CompletedEnemyProgressWithoutPhaseAnchor,
            "completed_enemy_progress_without_phase_anchor","Confirmed completed progress implied combat");
        auto boss=base;
        set(boss,TextAnchor::BossProgress,"23/24",.9074);
        boss.rest_phase_characters={"23/24",.99};
        expect_unknown(parse_fields(BossCombat{},boss).stage,FieldReason::UnreadableEnemyProgress,
            "unreadable_enemy_progress","Boss progress was confirmed by another region");
        boss.boss_progress_characters={"23/24",.99};
        check(expect_recognized(parse_fields(BossCombat{},boss).stage,FieldReason::UnfinishedEnemyProgressAnchors,
            "unfinished_enemy_progress_anchors","Confirmed boss progress was not combat")==Stage::Combat,
            "Confirmed boss progress stage changed");

        auto complete=base;
        set(complete,TextAnchor::RestPhase,"6/6",.99);
        const auto complete_fields=parse_fields(OrdinaryCombat{},complete);
        expect_unknown(complete_fields.stage,FieldReason::CompletedEnemyProgressWithoutPhaseAnchor,
            "completed_enemy_progress_without_phase_anchor","Completed enemy progress implied combat");

        auto waiting=complete;
        set(waiting,TextAnchor::WaitingPhase,"作战结束,等待队友完成作战",.95);
        const auto waiting_fields=parse_fields(OrdinaryCombat{},waiting);
        const auto waiting_stage=expect_recognized(waiting_fields.stage,FieldReason::FinishedWaitingText,
            "finished_waiting_text","Waiting text did not override completed progress");
        check(waiting_stage==Stage::Waiting,"Waiting stage changed");
        check_text(name(waiting_stage),"waiting","Waiting stage output name changed");

        auto readable_timer=base;
        readable_timer.tv_timer={"37",.99};
        const auto readable_timer_fields=parse_fields(OrdinaryCombat{},readable_timer);
        const auto timer=expect_recognized(readable_timer_fields.remaining_time,FieldReason::RectifiedTvSecondsText,
            "rectified_tv_seconds_text","Readable timer was not recognized");
        check(timer==37,"Readable timer value changed");

        auto countdown=readable_timer;
        countdown.countdown_green_pixels=250;
        countdown.countdown_glyph_runs=2;
        countdown.countdown_digits={"42",.95};
        const auto countdown_fields=parse_fields(OrdinaryCombat{},countdown);
        const auto seconds=expect_recognized(countdown_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Readable countdown was not recognized");
        check(seconds==42,"Countdown did not take precedence over TV timer");

        auto orange=countdown;
        orange.countdown_green_pixels=0;
        orange.countdown_orange_pixels=250;
        orange.countdown_digits={"09",.95};
        const auto orange_fields=parse_fields(OrdinaryCombat{},orange);
        check(expect_recognized(orange_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Orange countdown was not recognized")==9,"Orange countdown value changed");

        countdown.countdown_glyph_runs=1;
        countdown.countdown_digits={"7",.99};
        const auto single_digit_fields=parse_fields(OrdinaryCombat{},countdown);
        check(expect_recognized(single_digit_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Single-digit countdown was not recognized")==7,"Single-digit countdown value changed");

        countdown.countdown_glyph_runs=2;
        countdown.countdown_digits={"42",.949};
        const auto unreadable_countdown_fields=parse_fields(OrdinaryCombat{},countdown);
        expect_unknown(unreadable_countdown_fields.remaining_time,FieldReason::UnreadableCountdown,
            "unreadable_countdown","Unreadable countdown fell back to TV timer");

        countdown.countdown_glyph_runs=3;
        countdown.countdown_digits={"15",.998};
        const auto missing_digit_fields=parse_fields(OrdinaryCombat{},countdown);
        expect_unknown(missing_digit_fields.remaining_time,FieldReason::UnreadableCountdown,
            "unreadable_countdown","High-confidence countdown with a missing digit was recognized");

        countdown.countdown_digits={"115",.998};
        const auto matching_digits_fields=parse_fields(OrdinaryCombat{},countdown);
        check(expect_recognized(matching_digits_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Countdown matching the glyph count was rejected")==115,"Matching countdown value changed");

        countdown.countdown_digits={"123",.99};
        const auto three_digit_fields=parse_fields(OrdinaryCombat{},countdown);
        check(expect_recognized(three_digit_fields.remaining_time,FieldReason::CountdownDigits,
            "countdown_digits","Three-digit countdown was not recognized")==123,"Three-digit countdown value changed");

        countdown.countdown_glyph_runs=4;
        countdown.countdown_digits={"1234",.99};
        const auto long_countdown_fields=parse_fields(OrdinaryCombat{},countdown);
        expect_unknown(long_countdown_fields.remaining_time,FieldReason::UnreadableCountdown,
            "unreadable_countdown","Four-digit countdown was recognized");

        countdown.countdown_glyph_runs=2;
        countdown.countdown_digits={"42",.99};
        const auto rest_timer_fields=parse_fields(OrdinaryRest{},countdown);
        expect_unknown(rest_timer_fields.remaining_time,FieldReason::NoSupportedVisibleTimer,
            "no_supported_visible_timer","Rest accepted the countdown");

        countdown.countdown_green_pixels=249;
        countdown.tv_timer={"123",.95};
        const auto below_threshold_fields=parse_fields(OrdinaryCombat{},countdown);
        check(expect_recognized(below_threshold_fields.remaining_time,FieldReason::RectifiedTvSecondsText,
            "rectified_tv_seconds_text","Absent countdown changed TV recognition")==123,"TV timer value changed");

        auto low_timer=base;
        low_timer.tv_timer={"37",.5};
        const auto low_timer_fields=parse_fields(OrdinaryCombat{},low_timer);
        expect_unknown(low_timer_fields.remaining_time,FieldReason::UnreadableTvTimer,
            "unreadable_tv_timer","Low-confidence timer was recognized");

        auto failed_fields=blank_observations();
        set(failed_fields,TextAnchor::RoundLabel,"回合",.95);
        set(failed_fields,TextAnchor::CombatEscapeControl,"ESC",.95);
        set(failed_fields,TextAnchor::CombatViewControl,"查看",.95);
        failed_fields.combat_structure={3000,250,48,6};
        failed_fields.tv_timer={"?",.99};
        const auto before=classify(failed_fields);
        classification<OrdinaryCombat>(before,"Combat classification fixture changed");
        const auto failed=parse_fields(OrdinaryCombat{},failed_fields);
        expect_unknown(failed.stage,FieldReason::UnreadableEnemyProgress,
            "unreadable_enemy_progress","Failed stage did not remain unknown");
        expect_unknown(failed.remaining_time,FieldReason::UnreadableTvTimer,
            "unreadable_tv_timer","Failed timer did not remain unknown");
        const auto after=classify(failed_fields);
        classification<OrdinaryCombat>(after,"Field parsing changed combat classification");
        std::cout << "recognition: screen rules combat fields passed\n";
    }
}
}
