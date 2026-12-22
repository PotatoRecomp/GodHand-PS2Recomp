package com.ps2recomp.android;

import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.Arrays;
import java.util.List;

public final class GameMenuExtensions {

    private static native String[] nativeGetStyleState();
    private static native void nativeSelectStyle(int position);
    private static native void nativeSetStyleFlags(boolean enabled, boolean signal);
    private static native void nativeSaveGlobalStyles();
    private static native void nativeLoadGlobalStyles();

    private static final String URL_DONATE = "https://sociabuzz.com/chizuui/tribe";
    private static final String URL_DISCORD = "https://discord.gg/QUMGWeJDbr";
    private static final String URL_TG_CHAT = "https://t.me/indonesiarecompcomunity";
    private static final String URL_TG_CHANNEL = "https://t.me/potatorecomp";
    private static final String URL_REARMED = "https://github.com/God-Hand-Rearmed/God-Hand-Rearmed";

    private GameMenuExtensions() {}

    public static List<SettingsMenu.ExtraTab> createTabs(SettingsMenu menu) {
        return Arrays.asList(new StylesTab(), new CreditsTab());
    }

    public static void onAppStart(GameActivity activity) {
        AppUpdater.checkOnStartup(activity);
    }

    public static void onAppResume(GameActivity activity) {
        AppUpdater.onAppResume(activity);
    }

    public static void buildSystemExtras(SettingsMenu menu) {
        String tag = AppUpdater.getCurrentTag(menu.getActivity());
        menu.addActionRow("Check for Updates (" + tag + ")", "CHECK",
                v -> AppUpdater.checkNow(menu.getActivity()));
    }

    private static final class StylesTab implements SettingsMenu.ExtraTab {
        private static final String[] STYLE_TITLES = {
                "Style None (Off)",
                "Style S (D-Pad Up)",
                "Style E (D-Pad Right)",
                "Style X (D-Pad Down)",
                "Style Y (D-Pad Left)"
        };
        private static final String[] SET_NAMES = {
                "Square Chain", "Triangle", "Cross", "Down + Square", "Down + Triangle", "Down + Cross"
        };

        private boolean valid = false;
        private boolean enabled = false;
        private boolean signal = true;
        private int active = -1;
        private int usedMask = 0;
        private boolean hasGlobalFile = false;
        private int globalUsedMask = 0;
        private String status = "";
        private final String[] equipped = new String[6];
        private final String[] styleChains = new String[4];

        @Override
        public String getTitle() {
            return "Styles";
        }

        @Override
        public MenuIcons.Icon getIcon() {
            return MenuIcons.Icon.LAYERS;
        }

        @Override
        public void sync() {
            try {
                String[] raw = nativeGetStyleState();
                if (raw == null || raw.length < 16) return;
                valid = "1".equals(raw[0]);
                enabled = "1".equals(raw[1]);
                signal = "1".equals(raw[2]);
                try { active = Integer.parseInt(raw[3]); } catch (Throwable ignored) { active = -1; }
                try { usedMask = Integer.parseInt(raw[4]); } catch (Throwable ignored) { usedMask = 0; }
                status = raw[5] != null ? raw[5] : "";
                for (int i = 0; i < 6; i++) equipped[i] = raw[6 + i] != null ? raw[6 + i] : "";
                for (int i = 0; i < 4; i++) styleChains[i] = raw[12 + i] != null ? raw[12 + i] : "";
                if (raw.length >= 18) {
                    hasGlobalFile = "1".equals(raw[16]);
                    try { globalUsedMask = Integer.parseInt(raw[17]); } catch (Throwable ignored) { globalUsedMask = 0; }
                }
            } catch (Throwable ignored) {}
        }

        private static String formatSlots(int mask) {
            final char[] letters = {'S', 'E', 'X', 'Y'};
            StringBuilder sb = new StringBuilder();
            for (int i = 0; i < 4; i++) {
                if ((mask & (1 << i)) != 0) {
                    if (sb.length() > 0) sb.append('/');
                    sb.append(letters[i]);
                }
            }
            return sb.length() > 0 ? sb.toString() : "Default";
        }

        @Override
        public void buildContent(SettingsMenu menu) {
            menu.addSectionHeader("Moveset Switcher (S / E / X / Y)");
            menu.addToggleRow("Moveset Presets (S/E/X/Y)", enabled, v -> {
                enabled = v;
                nativeSetStyleFlags(enabled, signal);
                menu.rebuildContent();
            });
            menu.addToggleRow("Signal Style Switch", signal, v -> {
                signal = v;
                nativeSetStyleFlags(enabled, signal);
                menu.rebuildContent();
            });

            LinearLayout infoCard = menu.makeCardRow();
            TextView hint = menu.makeText(
                    "Techniques: tap L2 / R2 to cycle None, S, E, X, Y.\nIn play: tap D-Pad (Up=S, Right=E, Down=X, Left=Y) to switch live.",
                    12f, SettingsMenu.TEXT_MUTED, false);
            hint.setLineSpacing(menu.dp(2), 1.0f);
            infoCard.addView(hint, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));

            menu.addSectionHeader("Style Slots");
            if (!valid) {
                LinearLayout emptyCard = menu.makeCardRow();
                TextView tv = menu.makeText("Start or load a game to view & switch style slots.",
                        13f, SettingsMenu.TEXT_MUTED, false);
                emptyCard.addView(tv, new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
                return;
            }

            for (int at = 0; at <= 4; at++) {
                final int pos = at;
                final int slot = at - 1;
                final boolean isOn = (slot < 0) ? (active < 0) : (active == slot);
                final boolean isUsed = (slot < 0) || ((usedMask & (1 << slot)) != 0);

                LinearLayout card = menu.makeCardRow();
                LinearLayout col = new LinearLayout(menu.getActivity());
                col.setOrientation(LinearLayout.VERTICAL);

                TextView title = menu.makeText(STYLE_TITLES[at], 14, SettingsMenu.TEXT_PRIMARY, true);
                title.setSingleLine(true);
                title.setEllipsize(TextUtils.TruncateAt.END);
                col.addView(title);

                String subText;
                if (slot < 0) {
                    subText = isOn ? "Default game moveset active" : "Switch back to default game moveset";
                } else if (isOn) {
                    subText = (styleChains[slot] != null && !styleChains[slot].isEmpty()) ? styleChains[slot] : "Active";
                } else if (isUsed) {
                    subText = (styleChains[slot] != null && !styleChains[slot].isEmpty()) ? styleChains[slot] : "Saved slot";
                } else {
                    subText = "Empty - tap SELECT to copy current moves";
                }
                TextView sub = menu.makeText(subText, 11.5f, isOn ? 0xFF639BFF : SettingsMenu.TEXT_MUTED, false);
                sub.setMaxLines(2);
                sub.setEllipsize(TextUtils.TruncateAt.END);
                LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                slp.topMargin = menu.dp(2);
                col.addView(sub, slp);

                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
                clp.rightMargin = menu.dp(10);
                card.addView(col, clp);

                TextView btn = menu.makeActionButton(isOn ? "ACTIVE" : "SELECT", isOn, v -> {
                    if (pos > 0 && !enabled) {
                        enabled = true;
                        nativeSetStyleFlags(true, signal);
                    }
                    nativeSelectStyle(pos);
                    active = slot;
                    if (slot >= 0) usedMask |= (1 << slot);
                    UiDialog.showToast(menu.getActivity(),
                            STYLE_TITLES[pos] + " queued (applies on resume)",
                            false);
                    menu.rebuildContent();
                });
                card.addView(btn, new LinearLayout.LayoutParams(menu.dp(84), menu.dp(32)));
            }

            menu.addSectionHeader("Global Presets (Survives New Game)");
            {
                LinearLayout saveCard = menu.makeCardRow();
                LinearLayout col = new LinearLayout(menu.getActivity());
                col.setOrientation(LinearLayout.VERTICAL);
                TextView title = menu.makeText("Save S/E/X/Y to Global File", 14, SettingsMenu.TEXT_PRIMARY, true);
                col.addView(title);
                String saveSub = hasGlobalFile
                        ? ("Saved on disk: " + formatSlots(globalUsedMask) + " (style_presets.bin)")
                        : "Save current styles so they stay available in New Game";
                TextView sub = menu.makeText(saveSub, 11.5f, SettingsMenu.TEXT_MUTED, false);
                LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                slp.topMargin = menu.dp(2);
                col.addView(sub, slp);
                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
                clp.rightMargin = menu.dp(10);
                saveCard.addView(col, clp);
                TextView saveBtn = menu.makeActionButton("SAVE", true, v -> {
                    nativeSaveGlobalStyles();
                    hasGlobalFile = true;
                    globalUsedMask = usedMask;
                    UiDialog.showToast(menu.getActivity(), "Global presets save queued (applies on resume)", false);
                    menu.rebuildContent();
                });
                saveCard.addView(saveBtn, new LinearLayout.LayoutParams(menu.dp(84), menu.dp(32)));
            }
            {
                LinearLayout loadCard = menu.makeCardRow();
                LinearLayout col = new LinearLayout(menu.getActivity());
                col.setOrientation(LinearLayout.VERTICAL);
                TextView title = menu.makeText("Load Global Presets", 14, SettingsMenu.TEXT_PRIMARY, true);
                col.addView(title);
                String loadSub = hasGlobalFile
                        ? ("Restore " + formatSlots(globalUsedMask) + " into this save (locked moves skipped)")
                        : "No global preset saved yet";
                TextView sub = menu.makeText(loadSub, 11.5f, SettingsMenu.TEXT_MUTED, false);
                LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                        ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
                slp.topMargin = menu.dp(2);
                col.addView(sub, slp);
                LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
                clp.rightMargin = menu.dp(10);
                loadCard.addView(col, clp);
                TextView loadBtn = menu.makeActionButton("LOAD", false, v -> {
                    if (!hasGlobalFile) {
                        UiDialog.showToast(menu.getActivity(), "No global preset saved yet — tap SAVE first", false);
                        return;
                    }
                    if (!enabled) {
                        enabled = true;
                        nativeSetStyleFlags(true, signal);
                    }
                    nativeLoadGlobalStyles();
                    UiDialog.showToast(menu.getActivity(), "Global presets load queued (applies on resume)", false);
                    menu.rebuildContent();
                });
                loadCard.addView(loadBtn, new LinearLayout.LayoutParams(menu.dp(84), menu.dp(32)));
            }

            menu.addSectionHeader("Equipped Moves");
            LinearLayout eqCard = menu.makeCardRow();
            LinearLayout eqCol = new LinearLayout(menu.getActivity());
            eqCol.setOrientation(LinearLayout.VERTICAL);
            for (int i = 0; i < 6; i++) {
                String line = SET_NAMES[i] + ": " + (equipped[i] != null && !equipped[i].isEmpty() ? equipped[i] : "(empty)");
                TextView row = menu.makeText(line, 12f, SettingsMenu.TEXT_PRIMARY, false);
                if (i > 0) row.setPadding(0, menu.dp(3), 0, 0);
                eqCol.addView(row);
            }
            if (status != null && !status.isEmpty()) {
                TextView st = menu.makeText(status, 11.5f, 0xFF6FE08A, true);
                st.setPadding(0, menu.dp(6), 0, 0);
                eqCol.addView(st);
            }
            eqCard.addView(eqCol, new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT));
        }
    }

    private static final class CreditsTab implements SettingsMenu.ExtraTab {
        @Override
        public String getTitle() {
            return "Credits";
        }

        @Override
        public MenuIcons.Icon getIcon() {
            return MenuIcons.Icon.HEART;
        }

        @Override
        public void sync() {}

        @Override
        public void buildContent(SettingsMenu menu) {
            menu.addSectionHeader("Support");
            addLinkCard(menu, "Donate (SociaBuzz)", "Support Potato Recomp development", URL_DONATE, true);

            menu.addSectionHeader("Community");
            addLinkCard(menu, "Discord Potato Recomp", "discord.gg/QUMGWeJDbr", URL_DISCORD, false);
            addLinkCard(menu, "Telegram Chat Potato Recomp", "t.me/indonesiarecompcomunity", URL_TG_CHAT, false);
            addLinkCard(menu, "Telegram Channel Potato Recomp", "t.me/potatorecomp", URL_TG_CHANNEL, false);

            menu.addSectionHeader("Credits");
            addLinkCard(menu, "God Hand: Rearmed (Original)", "github.com/God-Hand-Rearmed/God-Hand-Rearmed", URL_REARMED, false);
        }

        private static void addLinkCard(SettingsMenu menu, String title, String subtitle, String url, boolean primary) {
            LinearLayout card = menu.makeCardRow();
            LinearLayout textCol = new LinearLayout(menu.getActivity());
            textCol.setOrientation(LinearLayout.VERTICAL);

            TextView tvTitle = menu.makeText(title, 14, SettingsMenu.TEXT_PRIMARY, true);
            tvTitle.setSingleLine(true);
            tvTitle.setEllipsize(TextUtils.TruncateAt.END);
            textCol.addView(tvTitle);

            TextView tvSub = menu.makeText(subtitle, 11.5f, SettingsMenu.TEXT_MUTED, false);
            tvSub.setSingleLine(true);
            tvSub.setEllipsize(TextUtils.TruncateAt.END);
            LinearLayout.LayoutParams slp = new LinearLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            slp.topMargin = menu.dp(2);
            textCol.addView(tvSub, slp);

            LinearLayout.LayoutParams clp = new LinearLayout.LayoutParams(0, ViewGroup.LayoutParams.WRAP_CONTENT, 1f);
            clp.rightMargin = menu.dp(10);
            card.addView(textCol, clp);

            View.OnClickListener open = v -> menu.getActivity().openUrl(url);
            TextView btn = menu.makeActionButton("OPEN", primary, open);
            card.addView(btn, new LinearLayout.LayoutParams(menu.dp(84), menu.dp(32)));
            card.setClickable(true);
            card.setOnClickListener(open);
        }
    }
}
