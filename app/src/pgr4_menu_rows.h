// pgr4-nx (2026-12-17, the user, asked whether PGR4 should get PGR3's motion blur setting: "Yes, add it"): PGR4's own
// row on the game menu's Settings tab (game_menu.h's SetGameMenuRows hook, set by renut_app.h before the menu is made):
// Motion blur, High / Low / Off (pgr4_motion_blur, render/draw.cpp; live: the motion blur's pipeline of the new value is
// made at its next draw). Under the anti-aliasing rows. After pgr3-nx's src/pgr3_menu_rows.h.
#pragma once

#include <string>
#include <vector>

#include "game_menu.h"
#include "game_menu_text.h"

namespace pgr4::menu {

struct MotionBlurText {
  const char *label, *high, *low, *help;  // help: %s is the menu's word for Off
};

// In the menu's languages' order (game_menu_text.h kMenuLanguageKeys).
inline const MotionBlurText kMotionBlurText[blur::kMenuLanguages] = {
    {"Motion blur", "High", "Low", "High: the game's own (6 samples). Low: 3 samples. %s: no motion blur."},
    {"Flou de mouvement", "Élevé", "Faible",
     "Élevé : celui du jeu (6 échantillons). Faible : 3 échantillons. %s : pas de flou de mouvement."},
    {"Bewegungsunschärfe", "Hoch", "Niedrig",
     "Hoch: wie im Spiel (6 Abtastungen). Niedrig: 3 Abtastungen. %s: keine Bewegungsunschärfe."},
    {"Sfocatura di movimento", "Alta", "Bassa",
     "Alta: quella del gioco (6 campioni). Bassa: 3 campioni. %s: nessuna sfocatura di movimento."},
    {"Desenfoque de movimiento", "Alto", "Bajo",
     "Alto: el del juego (6 muestras). Bajo: 3 muestras. %s: sin desenfoque de movimiento."},
    {"Rozmycie ruchu", "Wysokie", "Niskie", "Wysokie: jak w grze (6 próbek). Niskie: 3 próbki. %s: bez rozmycia ruchu."},
    {"Размытие в движении", "Высокое", "Низкое",
     "Высокое: как в игре (6 выборок). Низкое: 3 выборки. %s: без размытия в движении."},
    {"Desfoque de movimento", "Alto", "Baixo",
     "Alto: o do jogo (6 amostras). Baixo: 3 amostras. %s: sem desfoque de movimento."},
    {"モーションブラー", "高", "低", "高：ゲーム本来（6サンプル）。低：3サンプル。%s：モーションブラーなし。"},
    {"모션 블러", "높음", "낮음", "높음: 게임 기본(6샘플). 낮음: 3샘플. %s: 모션 블러 없음."},
    {"动态模糊", "高", "低", "高：游戏原有效果（6 个采样）。低：3 个采样。%s：无动态模糊。"},
    {"動態模糊", "高", "低", "高：遊戲原有效果（6 個取樣）。低：3 個取樣。%s：無動態模糊。"},
};

inline void Rows(std::vector<blur::GameMenuDialog::Setting> &settings, int language_row, const std::string &) {
  const MotionBlurText &t =
      kMotionBlurText[language_row >= 0 && language_row < blur::kMenuLanguages ? language_row : 0];
  const std::string off = blur::GameMenuText(blur::C_OFF);
  std::string help = t.help;
  if (const size_t at = help.find("%s"); at != std::string::npos)
    help.replace(at, 2, off);
  blur::GameMenuDialog::Setting x;
  x.label = t.label;
  x.key = "pgr4_motion_blur";
  x.help = std::move(help);
  x.choices = {{t.high, "0", "0"}, {t.low, "1", "1"}, {off, "2", "2"}};
  x.default_choice = 0;  // High: the game's own
  // Under the anti-aliasing rows (the base's, each per mode); at the end when none is there.
  size_t at = settings.size();
  for (size_t i = 0; i < settings.size(); ++i)
    if (settings[i].key.rfind("msaa_level", 0) == 0 || settings[i].key.rfind("banjo_renut_smaa", 0) == 0 ||
        settings[i].key.rfind("renut_aa_", 0) == 0)
      at = i + 1;
  settings.insert(settings.begin() + long(at), std::move(x));
}

}  // namespace pgr4::menu
