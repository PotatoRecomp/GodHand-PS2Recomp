package com.ps2recomp.android;

import android.text.TextUtils;
import android.view.View;
import android.view.ViewGroup;
import android.widget.LinearLayout;
import android.widget.TextView;

import java.util.Collections;
import java.util.List;

public final class GameMenuExtensions {

    private static final String URL_DONATE = "https://sociabuzz.com/chizuui/tribe";
    private static final String URL_DISCORD = "https://discord.gg/QUMGWeJDbr";
    private static final String URL_TG_CHAT = "https://t.me/indonesiarecompcomunity";
    private static final String URL_TG_CHANNEL = "https://t.me/potatorecomp";
    private static final String URL_REARMED = "https://github.com/God-Hand-Rearmed/God-Hand-Rearmed";

    private GameMenuExtensions() {}

    public static List<SettingsMenu.ExtraTab> createTabs(SettingsMenu menu) {
        return Collections.singletonList(new CreditsTab());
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
