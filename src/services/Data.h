#pragma once

#include "../models/AppState.h"

enum class SpotifyResult
{
    Success,
    NothingPlaying,
    RequestFailed
};

struct SpotifyPlayback
{
    SpotifyResult result = SpotifyResult::RequestFailed;
    Song song;
};

SpotifyPlayback getCurrentSong();