// The window's Cheats tab (beside Controls and Video): ImGui widgets for bofdq_cheats.h. Only in the window build.
#include "bofdq_cheats.h"

#include "bozo/app/settings_tabs.h"
#include "imgui.h"

#include <algorithm>
#include <cstdio>
#include <string>

namespace bofdq::cheats
{
    namespace
    {
        std::string warpName(const Warp &w)
        {
            char text[96];
            std::snprintf(text, sizeof text, "%s at (%.0f, %.0f)  (the exit from %s)", areaName(w.to).c_str(), w.x, w.y,
                          areaName(w.from).c_str());
            return text;
        }
    } // namespace

    void registerMenu()
    {
        bozo::app::ui::registerTab("Cheats", [] {
            auto toggle = [](const char *label, Cheat cheat, const char *description) {
                bool on = enabled(cheat);
                if (ImGui::Checkbox(label, &on))
                    setEnabled(cheat, on);
                ImGui::TextDisabled("%s", description);
                ImGui::Spacing();
            };
            toggle("Infinite HP", Cheat::InfiniteHp, "Keeps every party member's HP at its maximum.");
            toggle("Infinite AP", Cheat::InfiniteAp,
                   "Keeps every party member's AP at its maximum (not the dragon's: he acts until his AP is spent).");
            toggle("One-hit kills", Cheat::OneHitKills, "Every enemy dies at the first hit (its HP kept at 1).");
            toggle("Freeze the D-Counter", Cheat::FreezeDCounter,
                   "The D-Counter never rises (dragon powers, time): no game over at 100%.");
            toggle("No noise", Cheat::NoNoise,
                   "Leaves out the grainy noise the game lays over its areas: gone at once, back at the next area.");
            ImGui::Text("D-Counter: %.2f%%", dCounter() / 100.0);
            ImGui::SameLine();
            if (ImGui::Button("Reset to 0%"))
                setDCounter(0);

            ImGui::SeparatorText("Warp");
            const uint16_t now = area();
            ImGui::Text("Now in: %s", areaName(now).c_str());
            static int selected = 0;
            static bool here = false;
            ImGui::Checkbox("Only this area's points (teleport inside the map)", &here);
            if (selected >= static_cast<int>(kWarpCount))
                selected = 0;
            if (kWarpCount == 0)
                ImGui::TextDisabled("No destinations (the area files were not found at build time).");
            else
            {
                ImGui::SetNextItemWidth(460);
                if (ImGui::BeginCombo("Destination", warpName(kWarps[selected]).c_str()))
                {
                    for (int i = 0; i < static_cast<int>(kWarpCount); ++i)
                    {
                        if (here && kWarps[i].to != now)
                            continue;
                        if (ImGui::Selectable(warpName(kWarps[i]).c_str(), i == selected))
                            selected = i;
                    }
                    ImGui::EndCombo();
                }
                if (ImGui::Button("Warp"))
                    requestWarp(static_cast<size_t>(selected));
            }
            ImGui::TextDisabled("Every exit of every area (its spawn point there). Made through the game's own Warp_set the");
            ImGui::TextDisabled("next moment Ryu is under control (not in an event or a battle).");
            ImGui::TextDisabled("Warping ahead of the story can leave its events out of order: save first.");
            const std::string status = warpStatus();
            if (!status.empty())
                ImGui::TextWrapped("%s", status.c_str());

            ImGui::SeparatorText("Items");
            static int kind = 0, id = 1, count = 1;
            static const char *const kinds[] = {"Items", "Weapons", "Armor", "Shields", "Key items"};
            ImGui::SetNextItemWidth(140);
            if (ImGui::Combo("Kind", &kind, kinds, 5))
                id = 1;
            const int ids = static_cast<int>(itemCount(static_cast<uint8_t>(kind)));
            ImGui::SameLine();
            ImGui::SetNextItemWidth(220);
            if (ids == 0)
            {
                ImGui::InputInt("Id", &id);
                id = std::clamp(id, 1, 255);
            }
            else
            {
                id = std::clamp(id, 1, std::max(1, ids - 1));
                const std::string current = itemName(static_cast<uint8_t>(kind), static_cast<uint8_t>(id));
                if (ImGui::BeginCombo("Item", current.empty() ? "?" : current.c_str()))
                {
                    for (int i = 1; i < ids; ++i)
                    {
                        const std::string n = itemName(static_cast<uint8_t>(kind), static_cast<uint8_t>(i));
                        if (n.empty() || n[0] == '-')
                            continue;
                        if (ImGui::Selectable((n + "##" + std::to_string(i)).c_str(), i == id))
                            id = i;
                    }
                    ImGui::EndCombo();
                }
            }
            ImGui::SameLine();
            ImGui::SetNextItemWidth(90);
            ImGui::InputInt("Count", &count);
            count = std::clamp(count, 1, 99);
            ImGui::SameLine();
            if (ImGui::Button("Give"))
                giveItem(static_cast<uint8_t>(kind), static_cast<uint8_t>(id), count);
            ImGui::TextDisabled("Up to 10 a stack; the next empty slot otherwise. Key items given ahead of the story can");
            ImGui::TextDisabled("skip its events (the names appear once the game has loaded them).");
            const std::string items = itemStatus();
            if (!items.empty())
                ImGui::TextWrapped("%s", items.c_str());
            if (ImGui::TreeNode("Inventory"))
            {
                for (const Item &it : inventory())
                {
                    ImGui::Text("%s (%u:%u) x%u", itemName(it.kind, it.id).c_str(), it.kind, it.id, it.count);
                    ImGui::SameLine();
                    ImGui::PushID(it.kind * 256 + it.id);
                    if (ImGui::SmallButton("+1"))
                        giveItem(it.kind, it.id, 1);
                    ImGui::PopID();
                }
                ImGui::TreePop();
            }
        });
    }
} // namespace bofdq::cheats
