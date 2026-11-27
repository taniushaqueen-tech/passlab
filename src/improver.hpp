#pragma once
// Algoritm 4: ÎMBUNĂTĂȚIREA unei parole introduse de utilizator (metoda GREEDY)
//   Pornește de la parola utilizatorului și o ajustează în pași mici. La fiecare pas se generează
//   mai multe mutări candidate (inserare simbol/cifră/literă, inversare mare/mică, înlocuire),
//   preferând pozițiile din interiorul tiparelor previzibile (cuvinte, secvențe, ani), iar mutarea
//   care crește cel mai mult complexitatea reală (evaluată cu validatorul) este păstrată definitiv.
//   Se oprește când sunt îndeplinite toate criteriile și ținta de biți.
#include <string>
#include <utility>
#include <vector>

struct ImproveVariant {
    std::string label;                                 // ex. "Ajustare minimă"
    std::string password;                              // parola îmbunătățită
    std::vector<std::pair<std::string, bool>> parts;  // (text, a fost modificat?)
    int score = 0;
    std::string scoreLabel;
    double bits = 0;
    std::vector<std::string> changes;  // ce s-a schimbat, în română
};

struct ImproveResult {
    std::string message;  // gol, sau explicație când nu există variante
    std::vector<ImproveVariant> variants;
};

ImproveResult improvePassword(const std::string& utf8Password);
