#include "Copter.h"

#if MODE_MUSIC_ENABLED

#include <AP_Filesystem/AP_Filesystem.h>
#include <AP_Filesystem/posix_compat.h>

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

const AP_Param::GroupInfo ModeMusic::var_info[] = {
    // @Param: ENABLE
    // @DisplayName: Music mode enable
    // @Description: Enables disarmed music playback on ESCs running the matching custom AM32 music firmware.
    // Do not enable with standard ESC firmware.
    // @Values: 0:Disabled,1:Enabled
    // @User: Advanced
    // @RebootRequired: True
    AP_GROUPINFO_FLAGS("ENABLE", 1, ModeMusic, enable, 0, AP_PARAM_FLAG_ENABLE),

    // @Param: VOLUME
    // @DisplayName: Music default volume
    // @Description: Default volume for every motor until overridden by a VOLUME directive in the song file
    // @Range: 1 11
    // @Increment: 1
    // @User: Advanced
    AP_GROUPINFO("VOLUME", 2, ModeMusic, default_volume, 6),

    // @Param: SONG
    // @DisplayName: Music first song
    // @Description: Number of the first file opened from /APM/music using the songNNN.music filename format
    // @Range: 1 999
    // @Increment: 1
    // @User: Advanced
    AP_GROUPINFO("SONG", 3, ModeMusic, first_song, 1),

    // @Param: OPTIONS
    // @DisplayName: Music mode options
    // @Description: Music playback options
    // @Bitmask: 0:Loop numbered playlist
    // @User: Advanced
    AP_GROUPINFO("OPTIONS", 4, ModeMusic, options, 0),

    AP_GROUPEND
};

ModeMusic::ModeMusic() :
    Mode(),
    state(State::INERT),
    return_mode(Number::STABILIZE),
    song_fd(-1)
{
    AP_Param::setup_object_defaults(this, var_info);
}

bool ModeMusic::enabled() const
{
    return enable != 0 &&
           SRV_Channels::get_dshot_esc_type() != AP_HAL::RCOutput::DshotEscType::DSHOT_ESC_NONE;
}

bool ModeMusic::acquire_outputs()
{
    const uint32_t motor_mask = motors->get_motor_mask();
    track_count = 0;
    for (uint8_t channel = 0; channel < 32; channel++) {
        if ((motor_mask & (1U << channel)) == 0) {
            continue;
        }
        if (track_count >= MAX_TRACKS) {
            return false;
        }
        tracks[track_count].channel = channel;
        tracks[track_count].volume = constrain_int16(default_volume, 1, 11);
        tracks[track_count].note = -1;
        tracks[track_count].active = false;
        track_count++;
    }
    if (track_count == 0 || !hal.rcout->set_dshot_raw_output_mask(motor_mask)) {
        track_count = 0;
        return false;
    }
    raw_output_owned = true;
    return true;
}

void ModeMusic::release_outputs()
{
    if (raw_output_owned) {
        hal.rcout->set_dshot_raw_output_mask(0);
        raw_output_owned = false;
    }
}

bool ModeMusic::init(bool ignore_checks)
{
    if (!enabled() || motors->armed() || !rc().has_valid_input() ||
        channel_throttle->get_control_in() != 0 || copter.ap.motor_test || copter.ap.compass_mot) {
        return false;
    }

    return_mode = copter.flightmode->mode_number();
    if (return_mode == Number::MUSIC) {
        return_mode = Number::STABILIZE;
    }

    state = State::INERT;
    exit_requested = false;
    error_latched = false;
    esc_music_active = false;
    declared_tracks = 0;
    tempo_bpm = 0;
    paused_remaining_ms = 0;
    song_number = constrain_int16(first_song, 1, 999);

    if (!acquire_outputs()) {
        GCS_SEND_TEXT(MAV_SEVERITY_ERROR, "Music: DShot outputs unsupported");
        return false;
    }

    if (!open_song(song_number)) {
        enter_inert("song or /APM/music missing");
        return true;
    }

    // Once any entry packet may have been emitted, assume the ESC could be in
    // music mode and retain output ownership until a complete exit sequence.
    esc_music_active = true;
    if (!send_all(COMMAND_ENTER, 10)) {
        enter_inert("entry queue failed");
        return true;
    }

    state = State::ENTERING;
    transition_end_ms = AP_HAL::millis() + TRANSITION_MS;
    GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: entering song%03u", unsigned(song_number));
    return true;
}

void ModeMusic::run()
{
    motors->set_desired_spool_state(AP_Motors::DesiredSpoolState::SHUT_DOWN);
}

void ModeMusic::exit()
{
    close_song();
    // set_mode() prevents an early exit while raw output ownership is held.
    release_outputs();
}

void ModeMusic::request_switch(RC_Channel::AuxSwitchPos position)
{
    if (position == RC_Channel::AuxSwitchPos::LOW) {
        exit_requested = true;
        if (state != State::EXITING) {
            begin_exit();
        }
        return;
    }

    if (position == RC_Channel::AuxSwitchPos::MIDDLE && state == State::PLAYING) {
        const uint32_t now = AP_HAL::millis();
        paused_remaining_ms = int32_t(event_end_ms - now) > 0 ? event_end_ms - now : 0;
        silence_tracks();
        state = State::PAUSED;
        return;
    }

    if (position == RC_Channel::AuxSwitchPos::HIGH && state == State::PAUSED && !error_latched) {
        const uint32_t now = AP_HAL::millis();
        event_end_ms = now + paused_remaining_ms;
        next_refresh_ms = now;
        state = State::PLAYING;
    }
}

void ModeMusic::request_next()
{
    if (state != State::PLAYING && state != State::PAUSED) {
        return;
    }

    silence_tracks();
    event_end_ms = 0;
    paused_remaining_ms = 0;

    uint16_t next_song = song_number < 999 ? song_number + 1 : 1;
    if (!open_song(next_song)) {
        next_song = constrain_int16(first_song, 1, 999);
        if (!open_song(next_song)) {
            enter_inert("skip song missing; switch low");
            return;
        }
    }

    song_number = next_song;
    state = State::PLAYING;
    GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: skipped to song%03u", unsigned(song_number));
}

void ModeMusic::update()
{
    if (copter.flightmode != this) {
        return;
    }

    const uint32_t now = AP_HAL::millis();
    if (state == State::ENTERING) {
        if (int32_t(now - transition_end_ms) >= 0) {
            state = State::PLAYING;
            GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: playing");
        }
        return;
    }

    if (state == State::EXITING) {
        if (int32_t(now - transition_end_ms) >= 0) {
            finish_exit();
        }
        return;
    }

    if (state != State::PLAYING) {
        return;
    }

    if (!rc().has_valid_input()) {
        enter_inert("RC input lost; switch low");
        return;
    }

    if (event_end_ms != 0 && int32_t(now - event_end_ms) >= 0) {
        silence_tracks();
        event_end_ms = 0;
    }

    if (event_end_ms == 0) {
        if (!read_next_event(now) && !error_latched) {
            silence_tracks();
            if ((options.get() & 1U) != 0) {
                uint16_t next_song = song_number < 999 ? song_number + 1 : 1;
                if (!open_song(next_song)) {
                    next_song = constrain_int16(first_song, 1, 999);
                    if (!open_song(next_song)) {
                        enter_inert("playlist song missing; switch low");
                        return;
                    }
                }
                song_number = next_song;
                GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: song%03u", unsigned(song_number));
            } else {
                state = State::PAUSED;
                GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: end of song; switch low");
            }
        }
        return;
    }

    if (int32_t(now - next_refresh_ms) >= 0) {
        for (uint8_t i = 0; i < track_count; i++) {
            if (tracks[i].active && !send_raw(i, encoded_note(tracks[i]))) {
                enter_inert("note refresh failed; switch low");
                return;
            }
        }
        next_refresh_ms = now + REFRESH_MS;
    }
}

bool ModeMusic::open_song(uint16_t number)
{
    close_song();
    tempo_bpm = 0;
    declared_tracks = 0;
    for (uint8_t i = 0; i < track_count; i++) {
        tracks[i].volume = constrain_int16(default_volume, 1, 11);
        tracks[i].active = false;
        tracks[i].note = -1;
    }
    char path[32];
    hal.util->snprintf(path, sizeof(path), "/APM/music/song%03u.music", unsigned(number));
    song_fd = AP::FS().open(path, O_RDONLY);
    if (song_fd < 0) {
        return false;
    }

    line_number = 0;
    char line[LINE_SIZE];
    while (read_line(line, sizeof(line))) {
        char *start = line;
        while (isspace((unsigned char)*start)) {
            start++;
        }
        if (*start == 0 || *start == '#') {
            continue;
        }
        if (strcmp(start, "MUSICBOX 1") != 0) {
            close_song();
            return false;
        }
        return true;
    }
    close_song();
    return false;
}

void ModeMusic::close_song()
{
    if (song_fd >= 0) {
        AP::FS().close(song_fd);
        song_fd = -1;
    }
}

bool ModeMusic::read_line(char *line, uint16_t length)
{
    if (length > UINT8_MAX || !AP::FS().fgets(line, uint8_t(length), song_fd)) {
        return false;
    }
    line_number++;
    if (strlen(line) == length - 1) {
        enter_inert("song line too long; switch low");
        return false;
    }
    return true;
}

bool ModeMusic::read_next_event(uint32_t now_ms)
{
    char line[LINE_SIZE];
    while (read_line(line, sizeof(line))) {
        char *start = line;
        while (isspace((unsigned char)*start)) {
            start++;
        }
        char *end = start + strlen(start);
        while (end > start && isspace((unsigned char)end[-1])) {
            *--end = 0;
        }
        if (*start == 0 || *start == '#') {
            continue;
        }
        if (parse_directive(start)) {
            continue;
        }
        if (!parse_event(start, now_ms)) {
            enter_inert("malformed song line; switch low");
            return false;
        }
        return true;
    }
    return false;
}

bool ModeMusic::parse_directive(char *line)
{
    char *saveptr = nullptr;
    char copy[LINE_SIZE];
    strncpy(copy, line, sizeof(copy));
    copy[sizeof(copy) - 1] = 0;
    char *token = strtok_r(copy, " \t", &saveptr);
    if (token == nullptr) {
        return true;
    }

    if (strcasecmp(token, "TEMPO") == 0) {
        uint16_t value;
        const char *arg = strtok_r(nullptr, " \t", &saveptr);
        if (arg == nullptr || strtok_r(nullptr, " \t", &saveptr) != nullptr || !parse_uint(arg, 20, 400, value)) {
            return false;
        }
        tempo_bpm = value;
        return true;
    }

    if (strcasecmp(token, "TRACKS") == 0) {
        uint16_t value;
        const char *arg = strtok_r(nullptr, " \t", &saveptr);
        if (arg == nullptr ||
            strtok_r(nullptr, " \t", &saveptr) != nullptr ||
            !parse_uint(arg, 1, MAX_TRACKS, value) ||
            value != track_count) {
            return false;
        }
        declared_tracks = value;
        return true;
    }

    if (strncasecmp(token, "VOLUME", 6) != 0) {
        return false;
    }

    if (token[6] != 0) {
        uint16_t track_number;
        uint16_t volume;
        const char *arg = strtok_r(nullptr, " \t", &saveptr);
        if (!parse_uint(&token[6], 1, track_count, track_number) || arg == nullptr ||
            strtok_r(nullptr, " \t", &saveptr) != nullptr || !parse_uint(arg, 1, 11, volume)) {
            return false;
        }
        tracks[track_number - 1].volume = volume;
        return true;
    }

    uint8_t count = 0;
    uint8_t values[MAX_TRACKS];
    while ((token = strtok_r(nullptr, " \t", &saveptr)) != nullptr) {
        uint16_t value;
        if (count >= track_count || !parse_uint(token, 1, 11, value)) {
            return false;
        }
        values[count++] = value;
    }
    if (count != 1 && count != track_count) {
        return false;
    }
    for (uint8_t i = 0; i < track_count; i++) {
        tracks[i].volume = values[count == 1 ? 0 : i];
    }
    return true;
}

bool ModeMusic::parse_event(char *line, uint32_t now_ms)
{
    if (tempo_bpm == 0 || declared_tracks != track_count) {
        return false;
    }

    char *saveptr = nullptr;
    char *duration = strtok_r(line, " \t", &saveptr);
    if (duration == nullptr) {
        return false;
    }
    char *slash = strchr(duration, '/');
    if (slash == nullptr || strchr(slash + 1, '/') != nullptr) {
        return false;
    }
    *slash = 0;
    uint16_t numerator;
    uint16_t denominator;
    if (!parse_uint(duration, 1, 64, numerator) || !parse_uint(slash + 1, 1, 64, denominator)) {
        return false;
    }

    int8_t notes[MAX_TRACKS];
    for (uint8_t i = 0; i < track_count; i++) {
        const char *note = strtok_r(nullptr, " \t", &saveptr);
        if (note == nullptr) {
            return false;
        }
        if (strcmp(note, "---") == 0) {
            notes[i] = -1;
        } else if (strcmp(note, "R--") == 0) {
            notes[i] = -2;
        } else {
            notes[i] = parse_note(note);
            if (notes[i] < 0) {
                return false;
            }
        }
    }
    if (strtok_r(nullptr, " \t", &saveptr) != nullptr) {
        return false;
    }

    const uint64_t duration_ms = (240000ULL * numerator) / (uint64_t(tempo_bpm) * denominator);
    if (duration_ms == 0 || duration_ms > 3600000U) {
        return false;
    }

    for (uint8_t i = 0; i < track_count; i++) {
        tracks[i].note = notes[i];
        tracks[i].active = notes[i] >= 0;
        const uint16_t value = notes[i] >= 0 ? encoded_note(tracks[i]) : COMMAND_REST;
        if (!send_raw(i, value)) {
            return false;
        }
    }
    event_end_ms = now_ms + uint32_t(duration_ms);
    next_refresh_ms = now_ms + REFRESH_MS;
    return true;
}

bool ModeMusic::parse_uint(const char *text, uint16_t minimum, uint16_t maximum, uint16_t &value) const
{
    if (text == nullptr || *text == 0) {
        return false;
    }
    char *end = nullptr;
    const unsigned long parsed = strtoul(text, &end, 10);
    if (*end != 0 || parsed < minimum || parsed > maximum) {
        return false;
    }
    value = parsed;
    return true;
}

int8_t ModeMusic::parse_note(const char *text) const
{
    if (strlen(text) != 3 || text[2] < '0' || text[2] > '8') {
        return -1;
    }
    int8_t natural;
    switch (toupper((unsigned char)text[0])) {
    case 'C': natural = 0; break;
    case 'D': natural = 2; break;
    case 'E': natural = 4; break;
    case 'F': natural = 5; break;
    case 'G': natural = 7; break;
    case 'A': natural = 9; break;
    case 'B': natural = 11; break;
    default: return -1;
    }
    int8_t accidental;
    switch (text[1]) {
    case '$': accidental = -2; break;
    case 'b': accidental = -1; break;
    case '*': accidental = 0; break;
    case '#': accidental = 1; break;
    case '^': accidental = 2; break;
    default: return -1;
    }
    const int16_t key = (text[2] - '0') * 12 + natural + accidental - 9;
    return key >= 0 && key <= 87 ? key : -1;
}

uint16_t ModeMusic::encoded_note(const Track &track) const
{
    return uint16_t(track.volume) * 128U + uint8_t(track.note);
}

bool ModeMusic::send_raw(uint8_t track, uint16_t value, uint16_t repeats)
{
    return track < track_count && hal.rcout->send_dshot_raw(value, tracks[track].channel, repeats, false);
}

bool ModeMusic::send_all(uint16_t value, uint16_t repeats)
{
    for (uint8_t i = 0; i < track_count; i++) {
        if (!send_raw(i, value, repeats)) {
            return false;
        }
    }
    return true;
}

void ModeMusic::silence_tracks()
{
    for (uint8_t i = 0; i < track_count; i++) {
        send_raw(i, COMMAND_REST);
        tracks[i].active = false;
        tracks[i].note = -1;
    }
}

bool ModeMusic::begin_exit()
{
    close_song();
    if (!raw_output_owned) {
        finish_exit();
        return true;
    }
    if (!esc_music_active) {
        finish_exit();
        return true;
    }
    // Do not queue a separate rest first: four exit packets fit even if a
    // four-track event has just been queued, and AM32 silences the note when
    // the sixth exit packet is accepted.
    if (!send_all(COMMAND_EXIT, 10)) {
        state = State::INERT;
        error_latched = true;
        GCS_SEND_TEXT(MAV_SEVERITY_CRITICAL, "Music: exit queue failed; outputs inhibited");
        return false;
    }
    state = State::EXITING;
    transition_end_ms = AP_HAL::millis() + TRANSITION_MS;
    GCS_SEND_TEXT(MAV_SEVERITY_INFO, "Music: exiting");
    return true;
}

void ModeMusic::enter_inert(const char *reason)
{
    close_song();
    state = State::INERT;
    error_latched = true;
    if (esc_music_active) {
        silence_tracks();
    }
    GCS_SEND_TEXT(MAV_SEVERITY_ERROR, "Music: %s", reason);
}

void ModeMusic::finish_exit()
{
    esc_music_active = false;
    close_song();
    release_outputs();
    state = State::INERT;
    error_latched = false;
    const Mode::Number target = return_mode == Number::MUSIC ? Number::STABILIZE : return_mode;
    if (!copter.set_mode(target, ModeReason::AUX_FUNCTION)) {
        copter.set_mode(Number::STABILIZE, ModeReason::AUX_FUNCTION);
    }
}

#endif // MODE_MUSIC_ENABLED
