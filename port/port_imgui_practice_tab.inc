/* Practice ribbon tab — extracted from port_imgui_menu.cpp. Included into the same
 * translation unit; relies on the declarations already visible there. */
/* Defined alongside DrawPracticeOverlay below; used here in the ribbon tab. */
static void Practice_FormatFrames(unsigned long long frames, char* out, size_t cap);

static void DrawRibbonPracticeTab(void) {
    ImGui::TextWrapped("%s", TR(PORT_STR_PRACTICE_DESC));
    ImGui::Separator();

    ImGui::SeparatorText(TR(PORT_STR_SEC_OVERLAYS));
    bool t = Port_Config_GetPracticeShowTimer();
    if (ImGui::Checkbox(TR(PORT_STR_SHOW_IGT_TIMER), &t))
        Port_Config_SetPracticeShowTimer(t);
    bool in = Port_Config_GetPracticeShowInputs();
    if (ImGui::Checkbox(TR(PORT_STR_SHOW_INPUT_DISPLAY), &in))
        Port_Config_SetPracticeShowInputs(in);
    bool h = Port_Config_GetPracticeShowHistory();
    if (ImGui::Checkbox(TR(PORT_STR_SHOW_INPUT_HISTORY), &h))
        Port_Config_SetPracticeShowHistory(h);

    ImGui::SeparatorText(TR(PORT_STR_SEC_TIMER));
    char buf[32];
    Practice_FormatFrames(Port_Practice_ElapsedFrames(), buf, sizeof(buf));
    ImGui::Text("Elapsed: %s  (%llu frames)", buf, (unsigned long long)Port_Practice_ElapsedFrames());
    if (ImGui::Button(Port_Practice_TimerRunning() ? TR(PORT_STR_STOP) : TR(PORT_STR_START)))
        Port_Practice_TimerToggle();
    ImGui::SameLine();
    if (ImGui::Button(TR(PORT_STR_RESET_TIMER)))
        Port_Practice_TimerReset();
    ImGui::SameLine();
    if (ImGui::Button(TR(PORT_STR_SPLIT)))
        Port_Practice_AddSplit();

    int nsplits = Port_Practice_SplitCount();
    if (nsplits > 0) {
        ImGui::SameLine();
        if (ImGui::Button(TR(PORT_STR_CLEAR_SPLITS)))
            Port_Practice_ClearSplits();
        if (ImGui::BeginTable("##splits", 3,
                              ImGuiTableFlags_Borders | ImGuiTableFlags_RowBg | ImGuiTableFlags_SizingStretchProp)) {
            ImGui::TableSetupColumn("#");
            ImGui::TableSetupColumn(TR(PORT_STR_COL_TIME));
            ImGui::TableSetupColumn(TR(PORT_STR_COL_DELTA));
            ImGui::TableHeadersRow();
            unsigned long long prev = 0;
            for (int i = 0; i < nsplits; ++i) {
                unsigned long long f = Port_Practice_SplitAt(i);
                char tbuf[32], dbuf[32];
                Practice_FormatFrames(f, tbuf, sizeof(tbuf));
                Practice_FormatFrames(f - prev, dbuf, sizeof(dbuf));
                ImGui::TableNextRow();
                ImGui::TableSetColumnIndex(0);
                ImGui::Text("%d", i + 1);
                ImGui::TableSetColumnIndex(1);
                ImGui::TextUnformatted(tbuf);
                ImGui::TableSetColumnIndex(2);
                ImGui::Text("+%s", dbuf);
                prev = f;
            }
            ImGui::EndTable();
        }
    }

    ImGui::SeparatorText(TR(PORT_STR_SEC_PRACTICE_POINT));
    if (ImGui::Button(TR(PORT_STR_SET_POINT))) {
        if (Port_Practice_SetPoint())
            Port_DebugMenu_ToastFromExternal("Practice point set");
    }
    ImGui::SameLine();
    ImGui::BeginDisabled(!Port_Practice_HasPoint());
    if (ImGui::Button(TR(PORT_STR_RELOAD_POINT))) {
        Port_DebugMenu_ToastFromExternal(Port_Practice_LoadPoint() ? "Practice point loaded" : "Reload failed");
    }
    ImGui::EndDisabled();
    ImGui::SameLine();
    ImGui::TextDisabled("%s", Port_Practice_HasPoint() ? TR(PORT_STR_SET_TAG) : TR(PORT_STR_EMPTY));

    ImGui::SeparatorText(TR(PORT_STR_SEC_SPEED));
    float sm = Port_Config_GetPracticeSlowmo();
    if (ImGui::SliderFloat(TR(PORT_STR_SLOWMO), &sm, 0.1f, 1.0f, "%.2fx")) {
        Port_Config_SetPracticeSlowmo(sm);
    }
    ImGui::SameLine();
    if (ImGui::Button("1x"))
        Port_Config_SetPracticeSlowmo(1.0f);
    if (ImGui::Button(Port_Practice_IsPaused() ? TR(PORT_STR_RESUME) : TR(PORT_STR_PAUSE)))
        Port_Practice_TogglePause();

    ImGui::SeparatorText(TR(PORT_STR_SEC_HOTKEYS));
    ImGui::TextDisabled("Keyboard:  [ set point   ] reload   P pause   . frame-advance   ' reset   ; split\n"
                        "Gamepad:   hold Select + A reload / B set / X pause / Y advance / D-Up reset / D-Down split");
}
