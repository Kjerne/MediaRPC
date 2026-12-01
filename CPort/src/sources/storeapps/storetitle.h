#pragma once
// What a Store app's video id turned out to be (Netflix / Disney+ public title pages).

#include <QString>

namespace mrpc {

struct StoreTitle {
    bool found = false;
    bool show = false;
    QString name;              // movie or show name
    int season = 0, episode = 0;
    QString episodeTitle;
    int runtimeS = 0;          // episode runtime when known
    int year = 0;              // release year when the page gives it
    bool guessed = false;      // S/E worked out, not listed on the page
};

}  // namespace mrpc
