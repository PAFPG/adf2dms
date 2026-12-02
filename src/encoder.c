#include "encoder.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include "adf_bitmap.h"
#include "buffer.h"
#include "checksum.h"
#include "deep.h"
#include "file_io.h"
#include "heavy.h"
#include "medium.h"
#include "quick.h"
#include "rle.h"

enum
{
    INFO_BITS_NONE = 0,
    INFO_BITS_NOZERO = 1,
    INFO_BITS_BANNER = 8,
    INFO_BITS_FILE_ID_DIZ = 256,
    MACHINE_CPU_M68000 = 1,
    CPU_COPRO_NONE = 0,
    MACHINE_TYPE_AMIGA = 1,
    DISKETTE_TYPE_UNKNOWN = 0,
    DISKETTE_TYPE_AMIGA_OS1_OFS = 1,
    VERSION_CREATOR = 112,
    VERSION_NEEDED = 111,
    SPECIAL_TRACK_FILE_ID_DIZ = 80,
    SPECIAL_TRACK_BANNER = 0xFFFF,
    TRACK_HEADER_LENGTH = 20,
    INFO_HEADER_LENGTH = 50,
    PROGRESS_BAR_WIDTH = 12,
    VERBOSE_RLE_TEXT_LENGTH = 16,
    VERBOSE_FLAGS_TEXT_LENGTH = 4,
    CONTROL_FLAG_COMPRESSED = 1,
    CONTROL_FLAG_TREE = 2,
    CONTROL_FLAG_RLE_INPUT = 4
};

typedef struct ArchiveStats
{
    uint16_t highest_track;
    uint16_t lowest_track;
    uint32_t total_packed_size;
    uint32_t total_unpacked_size;
    uint16_t track_count;
} ArchiveStats;

typedef struct EncoderState
{
    Adf2dmsDeepState deep_state;
    Adf2dmsHeavyState heavy_state;
    Adf2dmsMode heavy_mode;
    Adf2dmsMediumState medium_state;
    Adf2dmsQuickState quick_state;
} EncoderState;

typedef struct HeavyCandidate
{
    ByteBuffer packed_track;
    Adf2dmsHeavyState final_state;
    uint16_t runtime_packed_length;
    uint8_t control_flags;
    bool valid;
} HeavyCandidate;

typedef struct PackedBlockInfo
{
    uint16_t archive_packed_length;
    uint16_t runtime_packed_length;
    uint16_t unpacked_length;
    uint16_t rle_length;
    Adf2dmsMode actual_mode;
    uint8_t control_flags;
    bool used_rle;
} PackedBlockInfo;

static void set_error_message(char* error,
                              size_t error_size,
                              const char* format,
                              ...) {
    va_list args;

    if (error == NULL || error_size == 0u) {
        return;
    }

    va_start(args, format);
    (void)vsnprintf(error, error_size, format, args);
    va_end(args);
}

static void write_u16_be(uint8_t* destination, uint16_t value) {
    destination[0] = (uint8_t)((value >> 8u) & 0xFFu);
    destination[1] = (uint8_t)(value & 0xFFu);
}

static void write_u32_be(uint8_t* destination, uint32_t value) {
    destination[0] = (uint8_t)((value >> 24u) & 0xFFu);
    destination[1] = (uint8_t)((value >> 16u) & 0xFFu);
    destination[2] = (uint8_t)((value >> 8u) & 0xFFu);
    destination[3] = (uint8_t)(value & 0xFFu);
}

static uint32_t elapsed_seconds(time_t start_time) {
    time_t end_time;
    double seconds;

    end_time = time(NULL);
    seconds = difftime(end_time, start_time);
    if (seconds <= 0.0) {
        return 0u;
    }

    return (uint32_t)seconds;
}

static const char* mode_name(Adf2dmsMode mode) {
    switch (mode) {
        case ADF2DMS_MODE_NOCOMP:
            return "nocomp";
        case ADF2DMS_MODE_SIMPLE:
            return "simple";
        case ADF2DMS_MODE_QUICK:
            return "quick";
        case ADF2DMS_MODE_MEDIUM:
            return "medium";
        case ADF2DMS_MODE_DEEP:
            return "deep";
        case ADF2DMS_MODE_HEAVY1:
            return "heavy1";
        case ADF2DMS_MODE_HEAVY2:
            return "heavy2";
    }

    return "unknown";
}

static const char* file_name_from_path(const char* path) {
    const char* last_separator;
    size_t index;

    last_separator = path;
    for (index = 0u; path[index] != '\0'; ++index) {
        if (path[index] == '\\' || path[index] == '/') {
            last_separator = path + index + 1u;
        }
    }

    return last_separator;
}

static void print_progress(const Adf2dmsOptions* options,
                           size_t processed_cylinders,
                           size_t total_cylinders) {
    char bar[PROGRESS_BAR_WIDTH + 1];
    size_t filled;
    size_t index;
    unsigned int percent;

    if (total_cylinders == 0u) {
        percent = 100u;
        filled = PROGRESS_BAR_WIDTH;
    } else {
        percent
            = (unsigned int)((processed_cylinders * 100u) / total_cylinders);
        filled = (processed_cylinders * PROGRESS_BAR_WIDTH
                  + (total_cylinders / 2u))
                 / total_cylinders;
        if (filled > PROGRESS_BAR_WIDTH) {
            filled = PROGRESS_BAR_WIDTH;
        }
    }

    for (index = 0u; index < PROGRESS_BAR_WIDTH; ++index) {
        bar[index] = index < filled ? 'o' : '.';
    }
    bar[PROGRESS_BAR_WIDTH] = '\0';

    printf("\r[%s] Compressing %s with %s mode | %u%%", bar,
           file_name_from_path(options->input_path), mode_name(options->mode),
           percent);
    fflush(stdout);
}

static void print_unused_cylinder(uint16_t cylinder_number) {
    printf(
        "\nCylinder %u is unused according to the bitmap and will be archived "
        "as empty\n",
        (unsigned int)cylinder_number);
}

static void print_nozero_reason(const char* reason) {
    printf("\nBitmap-based skipping disabled: %s\n", reason);
}

static void print_verbose_table_border(void) {
    printf("+-----+--------+-------+--------+--------+-------+-------+\n");
}

static void print_verbose_table_header(void) {
    print_verbose_table_border();
    printf("| %3s | %-6s | %5s | %6s | %-6s | %-5s | %5s |\n", "Cyl", "Kind",
           "Input", "Packed", "Mode", "Flags", "RLE");
    print_verbose_table_border();
}

static void format_verbose_flags(char* destination,
                                 size_t destination_size,
                                 uint8_t control_flags) {
    if (destination == NULL || destination_size < VERBOSE_FLAGS_TEXT_LENGTH) {
        return;
    }

    destination[0]
        = (control_flags & CONTROL_FLAG_COMPRESSED) != 0u ? 'C' : '-';
    destination[1] = (control_flags & CONTROL_FLAG_TREE) != 0u ? 'T' : '-';
    destination[2] = (control_flags & CONTROL_FLAG_RLE_INPUT) != 0u ? 'R' : '-';
    destination[3] = '\0';
}

static void print_verbose_cylinder(uint16_t cylinder_number,
                                   const PackedBlockInfo* block_info,
                                   bool zero_filled) {
    char rle_text[VERBOSE_RLE_TEXT_LENGTH];
    char flags_text[VERBOSE_FLAGS_TEXT_LENGTH];

    if (block_info->used_rle) {
        (void)snprintf(rle_text, sizeof(rle_text), "%u",
                       (unsigned int)block_info->rle_length);
    } else {
        (void)snprintf(rle_text, sizeof(rle_text), "-");
    }

    format_verbose_flags(flags_text, sizeof(flags_text),
                         block_info->control_flags);

    printf("| %3u | %-6s | %5u | %6u | %-6s | %-5s | %5s |\n",
           (unsigned int)cylinder_number, zero_filled ? "unused" : "data",
           (unsigned int)block_info->unpacked_length,
           (unsigned int)block_info->archive_packed_length,
           mode_name(block_info->actual_mode), flags_text, rle_text);
}

static bool validate_input_size(size_t input_size,
                                char* error,
                                size_t error_size) {
    if (input_size == 0u) {
        set_error_message(error, error_size, "Input file is empty");
        return false;
    }

    if ((input_size % ADF2DMS_TRACK_LENGTH) != 0u) {
        set_error_message(error, error_size,
                          "Input size must be a multiple of %u bytes",
                          (unsigned int)ADF2DMS_TRACK_LENGTH);
        return false;
    }

    return true;
}

static bool is_heavy_mode(Adf2dmsMode mode) {
    return mode == ADF2DMS_MODE_HEAVY1 || mode == ADF2DMS_MODE_HEAVY2;
}

static void fill_packed_block_info(PackedBlockInfo* block_info,
                                   size_t unpacked_length,
                                   const ByteBuffer* simple_track,
                                   uint16_t runtime_packed_length,
                                   Adf2dmsMode actual_mode,
                                   uint8_t control_flags,
                                   size_t archive_packed_length) {
    bool rle_available;
    bool used_rle;

    if (block_info == NULL) {
        return;
    }

    rle_available = simple_track != NULL && simple_track->data != NULL
                    && simple_track->length < unpacked_length;
    used_rle = false;

    if (actual_mode == ADF2DMS_MODE_SIMPLE || actual_mode == ADF2DMS_MODE_QUICK
        || actual_mode == ADF2DMS_MODE_MEDIUM
        || actual_mode == ADF2DMS_MODE_DEEP) {
        used_rle = rle_available;
    } else if (is_heavy_mode(actual_mode)) {
        used_rle = (control_flags & 4u) != 0u;
    }

    block_info->archive_packed_length = (uint16_t)archive_packed_length;
    block_info->runtime_packed_length = runtime_packed_length;
    block_info->unpacked_length = (uint16_t)unpacked_length;
    block_info->rle_length = used_rle && simple_track != NULL
                                 ? (uint16_t)simple_track->length
                                 : 0u;
    block_info->actual_mode = actual_mode;
    block_info->control_flags = control_flags;
    block_info->used_rle = used_rle;
}

static void reset_heavy_state(EncoderState* encoder_state) {
    adf2dms_heavy_state_init(&encoder_state->heavy_state);
    encoder_state->heavy_mode = ADF2DMS_MODE_NOCOMP;
}

static void heavy_candidate_init(HeavyCandidate* candidate) {
    byte_buffer_init(&candidate->packed_track);
    candidate->runtime_packed_length = 0u;
    candidate->control_flags = 0u;
    candidate->valid = false;
}

static void heavy_candidate_free(HeavyCandidate* candidate) {
    byte_buffer_free(&candidate->packed_track);
    candidate->valid = false;
}

static bool compress_heavy_variant(Adf2dmsMode mode,
                                   const uint8_t* input,
                                   size_t input_length,
                                   bool include_tree,
                                   bool use_rle_flag,
                                   const Adf2dmsHeavyState* initial_state,
                                   HeavyCandidate* candidate) {
    bool ok;

    if (mode == ADF2DMS_MODE_HEAVY1) {
        ok = adf2dms_heavy1_compress_with_state(
            input, input_length, initial_state, include_tree,
            &candidate->packed_track, &candidate->final_state);
    } else {
        ok = adf2dms_heavy2_compress_with_state(
            input, input_length, initial_state, include_tree,
            &candidate->packed_track, &candidate->final_state);
    }

    if (!ok) {
        return false;
    }

    candidate->runtime_packed_length = (uint16_t)input_length;
    candidate->control_flags
        = 1u | (include_tree ? 2u : 0u) | (use_rle_flag ? 4u : 0u);
    candidate->valid = true;
    return true;
}

static void select_better_heavy_candidate(HeavyCandidate* best,
                                          HeavyCandidate* candidate) {
    if (!candidate->valid) {
        heavy_candidate_free(candidate);
        return;
    }

    if (!best->valid
        || candidate->packed_track.length < best->packed_track.length
        || (candidate->packed_track.length == best->packed_track.length
            && candidate->control_flags < best->control_flags)) {
        heavy_candidate_free(best);
        *best = *candidate;
        candidate->packed_track.data = NULL;
        candidate->packed_track.length = 0u;
        candidate->packed_track.capacity = 0u;
        candidate->valid = false;
        return;
    }

    heavy_candidate_free(candidate);
}

static bool build_best_heavy_candidate(Adf2dmsMode mode,
                                       const uint8_t* track_data,
                                       size_t track_length,
                                       const ByteBuffer* simple_track,
                                       const Adf2dmsHeavyState* initial_state,
                                       HeavyCandidate* best,
                                       char* error,
                                       size_t error_size) {
    HeavyCandidate candidate;

    heavy_candidate_init(best);

    heavy_candidate_init(&candidate);
    if (!compress_heavy_variant(mode, track_data, track_length, true, false,
                                initial_state, &candidate)) {
        set_error_message(error, error_size,
                          "Out of memory while HEAVY-compressing track");
        heavy_candidate_free(best);
        return false;
    }
    select_better_heavy_candidate(best, &candidate);

    if (initial_state->tree_valid != 0u) {
        heavy_candidate_init(&candidate);
        if (compress_heavy_variant(mode, track_data, track_length, false, false,
                                   initial_state, &candidate)) {
            select_better_heavy_candidate(best, &candidate);
        } else {
            heavy_candidate_free(&candidate);
        }
    }

    if (simple_track->length < track_length) {
        heavy_candidate_init(&candidate);
        if (!compress_heavy_variant(mode, simple_track->data,
                                    simple_track->length, true, true,
                                    initial_state, &candidate)) {
            set_error_message(
                error, error_size,
                "Out of memory while HEAVY-compressing RLE track");
            heavy_candidate_free(best);
            return false;
        }
        select_better_heavy_candidate(best, &candidate);

        if (initial_state->tree_valid != 0u) {
            heavy_candidate_init(&candidate);
            if (compress_heavy_variant(mode, simple_track->data,
                                       simple_track->length, false, true,
                                       initial_state, &candidate)) {
                select_better_heavy_candidate(best, &candidate);
            } else {
                heavy_candidate_free(&candidate);
            }
        }
    }

    return true;
}

static bool build_packed_block(const uint8_t* track_data,
                               size_t unpacked_length,
                               Adf2dmsMode requested_mode,
                               ByteBuffer* packed_track,
                               uint16_t* runtime_packed_length,
                               Adf2dmsMode* actual_mode,
                               uint8_t* control_flags,
                               EncoderState* encoder_state,
                               PackedBlockInfo* block_info,
                               char* error,
                               size_t error_size) {
    ByteBuffer medium_track;
    ByteBuffer deep_track;
    ByteBuffer quick_track;
    ByteBuffer simple_track;
    HeavyCandidate heavy_candidate;
    Adf2dmsDeepState next_deep_state;
    Adf2dmsMediumState next_medium_state;
    Adf2dmsQuickState next_quick_state;
    const uint8_t* selected_data;
    size_t selected_length;

    byte_buffer_init(packed_track);
    byte_buffer_init(&deep_track);
    byte_buffer_init(&medium_track);
    byte_buffer_init(&simple_track);
    byte_buffer_init(&quick_track);
    heavy_candidate_init(&heavy_candidate);

    if (block_info != NULL) {
        memset(block_info, 0, sizeof(*block_info));
    }

    if (unpacked_length > UINT16_MAX) {
        set_error_message(error, error_size,
                          "Track is too large for DMS header: %zu bytes",
                          unpacked_length);
        return false;
    }

    selected_data = track_data;
    selected_length = unpacked_length;
    *runtime_packed_length = (uint16_t)unpacked_length;
    *actual_mode = ADF2DMS_MODE_NOCOMP;
    *control_flags = 0u;

    if (requested_mode == ADF2DMS_MODE_NOCOMP) {
        adf2dms_deep_state_init(&encoder_state->deep_state);
        reset_heavy_state(encoder_state);
        adf2dms_medium_state_init(&encoder_state->medium_state);
        adf2dms_quick_state_init(&encoder_state->quick_state);
        if (!byte_buffer_append(packed_track, selected_data, selected_length)) {
            set_error_message(error, error_size,
                              "Out of memory while packing track");
            return false;
        }
        fill_packed_block_info(block_info, unpacked_length, NULL,
                               *runtime_packed_length, *actual_mode,
                               *control_flags, packed_track->length);
        return true;
    }

    if (!adf2dms_rle_compress(track_data, unpacked_length, &simple_track)) {
        set_error_message(error, error_size,
                          "Out of memory while RLE-compressing track");
        goto fail;
    }

    if (simple_track.length < selected_length) {
        selected_data = simple_track.data;
        selected_length = simple_track.length;
        *runtime_packed_length = (uint16_t)simple_track.length;
        *actual_mode = ADF2DMS_MODE_SIMPLE;
    }

    if (requested_mode == ADF2DMS_MODE_QUICK) {
        if (!adf2dms_quick_compress_with_state(
                simple_track.data, simple_track.length,
                &encoder_state->quick_state, &quick_track, &next_quick_state)) {
            set_error_message(error, error_size,
                              "Out of memory while QUICK-compressing track");
            goto fail;
        }

        if (quick_track.length < selected_length) {
            selected_data = quick_track.data;
            selected_length = quick_track.length;
            *runtime_packed_length = (uint16_t)simple_track.length;
            *actual_mode = ADF2DMS_MODE_QUICK;
            *control_flags = 1u;
            encoder_state->quick_state = next_quick_state;
        }
    }

    if (requested_mode == ADF2DMS_MODE_MEDIUM) {
        if (!adf2dms_medium_compress_with_state(
                simple_track.data, simple_track.length,
                &encoder_state->medium_state, &medium_track,
                &next_medium_state)) {
            set_error_message(error, error_size,
                              "Out of memory while MEDIUM-compressing track");
            goto fail;
        }

        if (medium_track.length < selected_length) {
            selected_data = medium_track.data;
            selected_length = medium_track.length;
            *runtime_packed_length = (uint16_t)simple_track.length;
            *actual_mode = ADF2DMS_MODE_MEDIUM;
            *control_flags = 1u;
            encoder_state->medium_state = next_medium_state;
        }
    }

    if (requested_mode == ADF2DMS_MODE_DEEP) {
        if (!adf2dms_deep_compress_with_state(
                simple_track.data, simple_track.length,
                &encoder_state->deep_state, &deep_track, &next_deep_state)) {
            set_error_message(error, error_size,
                              "Out of memory while DEEP-compressing track");
            goto fail;
        }

        if (deep_track.length < selected_length) {
            selected_data = deep_track.data;
            selected_length = deep_track.length;
            *runtime_packed_length = (uint16_t)simple_track.length;
            *actual_mode = ADF2DMS_MODE_DEEP;
            *control_flags = 1u;
            encoder_state->deep_state = next_deep_state;
        }
    }

    if (is_heavy_mode(requested_mode)) {
        if (encoder_state->heavy_mode != requested_mode) {
            adf2dms_heavy_state_init(&encoder_state->heavy_state);
        }

        if (!build_best_heavy_candidate(requested_mode, track_data,
                                        unpacked_length, &simple_track,
                                        &encoder_state->heavy_state,
                                        &heavy_candidate, error, error_size)) {
            goto fail;
        }

        if (heavy_candidate.valid
            && heavy_candidate.packed_track.length < selected_length) {
            selected_data = heavy_candidate.packed_track.data;
            selected_length = heavy_candidate.packed_track.length;
            *runtime_packed_length = heavy_candidate.runtime_packed_length;
            *actual_mode = requested_mode;
            *control_flags = heavy_candidate.control_flags;
            encoder_state->heavy_state = heavy_candidate.final_state;
            encoder_state->heavy_mode = requested_mode;
        }
    }

    if (*actual_mode != ADF2DMS_MODE_QUICK) {
        adf2dms_quick_state_init(&encoder_state->quick_state);
    }

    if (*actual_mode != ADF2DMS_MODE_MEDIUM) {
        adf2dms_medium_state_init(&encoder_state->medium_state);
    }

    if (*actual_mode != ADF2DMS_MODE_DEEP) {
        adf2dms_deep_state_init(&encoder_state->deep_state);
    }

    if (!is_heavy_mode(*actual_mode)) {
        reset_heavy_state(encoder_state);
    }

    if (!byte_buffer_append(packed_track, selected_data, selected_length)) {
        set_error_message(error, error_size,
                          "Out of memory while packing track");
        goto fail;
    }

    fill_packed_block_info(block_info, unpacked_length, &simple_track,
                           *runtime_packed_length, *actual_mode, *control_flags,
                           packed_track->length);

    byte_buffer_free(&deep_track);
    heavy_candidate_free(&heavy_candidate);
    byte_buffer_free(&medium_track);
    byte_buffer_free(&quick_track);
    byte_buffer_free(&simple_track);
    return true;

fail:
    byte_buffer_free(&deep_track);
    heavy_candidate_free(&heavy_candidate);
    byte_buffer_free(&medium_track);
    byte_buffer_free(&quick_track);
    byte_buffer_free(&simple_track);
    byte_buffer_free(packed_track);
    return false;
}

static bool append_track_header(ByteBuffer* archive,
                                uint16_t track_number,
                                uint16_t archive_packed_length,
                                uint16_t runtime_packed_length,
                                uint16_t unpacked_length,
                                uint8_t control_flags,
                                Adf2dmsMode actual_mode,
                                uint16_t unpacked_checksum,
                                uint16_t packed_crc,
                                char* error,
                                size_t error_size) {
    uint8_t header[TRACK_HEADER_LENGTH];
    uint16_t header_crc;

    memset(header, 0, sizeof(header));
    header[0] = 'T';
    header[1] = 'R';
    write_u16_be(header + 2, track_number);
    write_u16_be(header + 4, 0u);
    write_u16_be(header + 6, archive_packed_length);
    write_u16_be(header + 8, runtime_packed_length);
    write_u16_be(header + 10, unpacked_length);
    header[12] = control_flags;
    header[13] = (uint8_t)actual_mode;
    write_u16_be(header + 14, unpacked_checksum);
    write_u16_be(header + 16, packed_crc);

    header_crc = adf2dms_crc16_arc(header, 18u);
    write_u16_be(header + 18, header_crc);

    if (!byte_buffer_append(archive, header, sizeof(header))) {
        set_error_message(error, error_size,
                          "Out of memory while writing track header");
        return false;
    }

    return true;
}

static bool append_track(ByteBuffer* payload,
                         const uint8_t* track_data,
                         uint16_t track_number,
                         Adf2dmsMode requested_mode,
                         ArchiveStats* stats,
                         EncoderState* encoder_state,
                         PackedBlockInfo* block_info,
                         char* error,
                         size_t error_size) {
    ByteBuffer packed_track;
    Adf2dmsMode actual_mode;
    uint8_t control_flags;
    uint16_t runtime_packed_length;
    uint16_t unpacked_checksum;
    uint16_t packed_crc;

    if (!build_packed_block(track_data, ADF2DMS_TRACK_LENGTH, requested_mode,
                            &packed_track, &runtime_packed_length, &actual_mode,
                            &control_flags, encoder_state, block_info, error,
                            error_size)) {
        return false;
    }

    unpacked_checksum = adf2dms_checksum16(track_data, ADF2DMS_TRACK_LENGTH);
    packed_crc = adf2dms_crc16_arc(packed_track.data, packed_track.length);

    if (!append_track_header(
            payload, track_number, (uint16_t)packed_track.length,
            runtime_packed_length, (uint16_t)ADF2DMS_TRACK_LENGTH,
            control_flags, actual_mode, unpacked_checksum, packed_crc, error,
            error_size)) {
        byte_buffer_free(&packed_track);
        return false;
    }

    if (!byte_buffer_append(payload, packed_track.data, packed_track.length)) {
        byte_buffer_free(&packed_track);
        set_error_message(error, error_size,
                          "Out of memory while writing packed track");
        return false;
    }

    stats->total_packed_size += (uint32_t)packed_track.length;
    stats->total_unpacked_size += (uint32_t)ADF2DMS_TRACK_LENGTH;
    if (stats->track_count == 0u) {
        stats->lowest_track = track_number;
        stats->highest_track = track_number;
    } else {
        if (track_number < stats->lowest_track) {
            stats->lowest_track = track_number;
        }
        if (track_number > stats->highest_track) {
            stats->highest_track = track_number;
        }
    }
    stats->track_count += 1u;

    byte_buffer_free(&packed_track);
    return true;
}

/* ---------------------------------------------------------------------------
 * HEAVY batch helper
 *
 * Processes up to max_batch_count cylinders starting at start_cylinder_index.
 * Accumulates HEAVY-input bytes (after RLE decision) and stops adding cylinders
 * once the running total reaches HEAVY_BATCH_THRESHOLD — matching the original
 * DMS encoder behaviour.  The number of cylinders actually processed is written
 * to *actual_batch_count_out so the caller can advance its cylinder index.
 * ---------------------------------------------------------------------------
 */
static bool append_heavy_batch(ByteBuffer* payload,
                               Adf2dmsMode mode,
                               const uint8_t* adf_data,
                               size_t start_cylinder_index,
                               size_t max_batch_count,
                               const bool* zero_filled_array,
                               ArchiveStats* stats,
                               Adf2dmsHeavyState* heavy_state,
                               const Adf2dmsOptions* options,
                               PackedBlockInfo* block_infos,
                               size_t* actual_batch_count_out,
                               char* error,
                               size_t error_size) {
    /* Per-cylinder working data — sized for the full disk (HEAVY_BATCH_MAX) */
    const uint8_t* inputs[HEAVY_BATCH_MAX];
    size_t input_lengths[HEAVY_BATCH_MAX];
    bool use_rle[HEAVY_BATCH_MAX];
    ByteBuffer rle_buffers[HEAVY_BATCH_MAX];
    ByteBuffer batch_outputs[HEAVY_BATCH_MAX];
    uint8_t batch_flags[HEAVY_BATCH_MAX];
    uint16_t batch_runtime_lengths[HEAVY_BATCH_MAX];
    uint8_t zero_track[ADF2DMS_TRACK_LENGTH];
    Adf2dmsHeavyState next_heavy_state;
    size_t batch_index;
    bool batch_ok;

    memset(zero_track, 0, sizeof(zero_track));

    /* Initialise buffer arrays so cleanup is always safe */
    for (batch_index = 0u; batch_index < max_batch_count; ++batch_index) {
        byte_buffer_init(&rle_buffers[batch_index]);
        byte_buffer_init(&batch_outputs[batch_index]);
    }

    /* ---- Step 1: choose raw or RLE input per cylinder -------------------- */
    for (batch_index = 0u; batch_index < max_batch_count; ++batch_index) {
        size_t cyl = start_cylinder_index + batch_index;
        const uint8_t* raw = zero_filled_array[batch_index]
                                 ? zero_track
                                 : adf_data + cyl * ADF2DMS_TRACK_LENGTH;

        if (!adf2dms_rle_compress(raw, ADF2DMS_TRACK_LENGTH,
                                  &rle_buffers[batch_index])) {
            set_error_message(
                error, error_size,
                "Out of memory while RLE-compressing cylinder %zu", cyl);
            goto fail;
        }

        if (rle_buffers[batch_index].length < ADF2DMS_TRACK_LENGTH) {
            inputs[batch_index] = rle_buffers[batch_index].data;
            input_lengths[batch_index] = rle_buffers[batch_index].length;
            use_rle[batch_index] = true;
        } else {
            inputs[batch_index] = raw;
            input_lengths[batch_index] = ADF2DMS_TRACK_LENGTH;
            use_rle[batch_index] = false;
        }
    }

    /* ---- Step 2: batch-compress all max_batch_count cylinders, one tree ----
     */
    {
        size_t actual_batch_count = 0u;
        if (mode == ADF2DMS_MODE_HEAVY1) {
            batch_ok = adf2dms_heavy1_compress_batch(
                inputs, input_lengths, use_rle, max_batch_count, heavy_state,
                batch_outputs, batch_flags, batch_runtime_lengths,
                &next_heavy_state, &actual_batch_count);
        } else {
            batch_ok = adf2dms_heavy2_compress_batch(
                inputs, input_lengths, use_rle, max_batch_count, heavy_state,
                batch_outputs, batch_flags, batch_runtime_lengths,
                &next_heavy_state, &actual_batch_count);
        }

        if (!batch_ok) {
            set_error_message(error, error_size,
                              "Out of memory during HEAVY batch compression");
            goto fail;
        }

        /* ---- Step 3: emit each cylinder's track header + packed data --------
         */
        for (batch_index = 0u; batch_index < actual_batch_count;
             ++batch_index) {
            size_t cyl = start_cylinder_index + batch_index;
            uint16_t track_number = (uint16_t)cyl;
            const uint8_t* raw_data
                = zero_filled_array[batch_index]
                      ? zero_track
                      : adf_data + cyl * ADF2DMS_TRACK_LENGTH;

            /* Always use the HEAVY batch output.  A per-cylinder NOCOMP
             * fallback would break window-state continuity for subsequent
             * cylinders in the same batch whose tokens were tokenised with the
             * full HEAVY stream. */
            {
                uint16_t unpacked_checksum
                    = adf2dms_checksum16(raw_data, ADF2DMS_TRACK_LENGTH);
                uint16_t packed_crc
                    = adf2dms_crc16_arc(batch_outputs[batch_index].data,
                                        batch_outputs[batch_index].length);

                if (!append_track_header(
                        payload, track_number,
                        (uint16_t)batch_outputs[batch_index].length,
                        batch_runtime_lengths[batch_index],
                        (uint16_t)ADF2DMS_TRACK_LENGTH,
                        batch_flags[batch_index], mode, unpacked_checksum,
                        packed_crc, error, error_size)) {
                    goto fail;
                }

                if (!byte_buffer_append(payload,
                                        batch_outputs[batch_index].data,
                                        batch_outputs[batch_index].length)) {
                    set_error_message(
                        error, error_size,
                        "Out of memory while writing HEAVY batch track");
                    goto fail;
                }

                if (block_infos != NULL) {
                    ByteBuffer rle_buf_ref = rle_buffers[batch_index];
                    fill_packed_block_info(
                        &block_infos[batch_index], ADF2DMS_TRACK_LENGTH,
                        use_rle[batch_index] ? &rle_buf_ref : NULL,
                        batch_runtime_lengths[batch_index], mode,
                        batch_flags[batch_index],
                        batch_outputs[batch_index].length);
                }

                stats->total_packed_size
                    += (uint32_t)batch_outputs[batch_index].length;
            }

            stats->total_unpacked_size += (uint32_t)ADF2DMS_TRACK_LENGTH;
            if (stats->track_count == 0u) {
                stats->lowest_track = track_number;
                stats->highest_track = track_number;
            } else {
                if (track_number < stats->lowest_track)
                    stats->lowest_track = track_number;
                if (track_number > stats->highest_track)
                    stats->highest_track = track_number;
            }
            stats->track_count += 1u;
        }

        *actual_batch_count_out = actual_batch_count;
    } /* end of Step 2+3 block */

    /* Update heavy state for the next batch */
    *heavy_state = next_heavy_state;

    for (batch_index = 0u; batch_index < max_batch_count; ++batch_index) {
        byte_buffer_free(&rle_buffers[batch_index]);
        byte_buffer_free(&batch_outputs[batch_index]);
    }
    return true;

fail:
    for (batch_index = 0u; batch_index < max_batch_count; ++batch_index) {
        byte_buffer_free(&rle_buffers[batch_index]);
        byte_buffer_free(&batch_outputs[batch_index]);
    }
    return false;
}

static bool append_special_track(ByteBuffer* archive,
                                 const uint8_t* data,
                                 size_t data_length,
                                 uint16_t track_number,
                                 Adf2dmsMode requested_mode,
                                 EncoderState* encoder_state,
                                 uint32_t* packed_total,
                                 uint32_t* unpacked_total,
                                 char* error,
                                 size_t error_size) {
    ByteBuffer packed_track;
    Adf2dmsMode actual_mode;
    uint8_t control_flags;
    uint16_t runtime_packed_length;
    uint16_t unpacked_checksum;
    uint16_t packed_crc;

    if (!build_packed_block(data, data_length, requested_mode, &packed_track,
                            &runtime_packed_length, &actual_mode,
                            &control_flags, encoder_state, NULL, error,
                            error_size)) {
        return false;
    }

    unpacked_checksum = adf2dms_checksum16(data, data_length);
    packed_crc = adf2dms_crc16_arc(packed_track.data, packed_track.length);

    if (!append_track_header(
            archive, track_number, (uint16_t)packed_track.length,
            runtime_packed_length, (uint16_t)data_length, control_flags,
            actual_mode, unpacked_checksum, packed_crc, error, error_size)) {
        byte_buffer_free(&packed_track);
        return false;
    }

    if (!byte_buffer_append(archive, packed_track.data, packed_track.length)) {
        byte_buffer_free(&packed_track);
        set_error_message(error, error_size,
                          "Out of memory while writing special track");
        return false;
    }

    if (packed_total != NULL) {
        *packed_total += (uint32_t)packed_track.length;
    }

    if (unpacked_total != NULL) {
        *unpacked_total += (uint32_t)data_length;
    }

    byte_buffer_free(&packed_track);

    return true;
}

static bool append_file_header(ByteBuffer* archive,
                               const ArchiveStats* stats,
                               uint32_t source_mtime,
                               uint32_t time_elapsed,
                               Adf2dmsMode requested_mode,
                               uint32_t total_packed_size,
                               uint32_t total_unpacked_size,
                               uint32_t info_bits,
                               char* error,
                               size_t error_size) {
    uint8_t file_header[ADF2DMS_FILE_HEADER_LENGTH];
    uint8_t* info_header;
    uint16_t info_crc;

    memset(file_header, 0, sizeof(file_header));
    memcpy(file_header, "DMS!", 4u);

    info_header = file_header + 4;
    write_u32_be(info_header + 4, info_bits);
    write_u32_be(info_header + 8, source_mtime);
    write_u16_be(info_header + 12, stats->lowest_track);
    write_u16_be(info_header + 14, stats->highest_track);
    write_u32_be(info_header + 16, total_packed_size);
    write_u32_be(info_header + 20, total_unpacked_size);
    write_u16_be(info_header + 24, 0u);
    write_u16_be(info_header + 26, 0u);
    write_u16_be(info_header + 28, MACHINE_CPU_M68000);
    write_u16_be(info_header + 30, CPU_COPRO_NONE);
    write_u16_be(info_header + 32, MACHINE_TYPE_AMIGA);
    write_u16_be(info_header + 34, DISKETTE_TYPE_UNKNOWN);
    write_u16_be(info_header + 36, 0u);
    write_u32_be(info_header + 38, time_elapsed);
    write_u16_be(info_header + 42, VERSION_CREATOR);
    write_u16_be(info_header + 44, VERSION_NEEDED);
    write_u16_be(info_header + 46, DISKETTE_TYPE_AMIGA_OS1_OFS);
    write_u16_be(info_header + 48, (uint16_t)requested_mode);

    info_crc = adf2dms_crc16_arc(info_header, INFO_HEADER_LENGTH);
    write_u16_be(file_header + 54, info_crc);

    if (!byte_buffer_append(archive, file_header, sizeof(file_header))) {
        set_error_message(error, error_size,
                          "Out of memory while writing file header");
        return false;
    }

    return true;
}

bool adf2dms_encode(const Adf2dmsOptions* options,
                    Adf2dmsEncodeResult* result,
                    char* error,
                    size_t error_size) {
    ByteBuffer input_data;
    ByteBuffer fileid_data;
    ByteBuffer banner_data;
    ByteBuffer banner_track;
    ByteBuffer payload;
    ByteBuffer archive;
    ArchiveStats stats;
    Adf2dmsCylinderUsage cylinder_usage;
    EncoderState encoder_state;
    uint32_t info_bits;
    uint32_t source_mtime;
    uint32_t total_packed_size;
    uint32_t total_unpacked_size;
    time_t start_time;
    size_t cylinder_index;
    size_t total_cylinders;
    size_t processed_cylinders;
    bool show_status_output;
    uint8_t zero_track[ADF2DMS_TRACK_LENGTH];

    byte_buffer_init(&input_data);
    byte_buffer_init(&fileid_data);
    byte_buffer_init(&banner_data);
    byte_buffer_init(&banner_track);
    byte_buffer_init(&payload);
    byte_buffer_init(&archive);
    adf2dms_cylinder_usage_init(&cylinder_usage);
    memset(&stats, 0, sizeof(stats));
    adf2dms_deep_state_init(&encoder_state.deep_state);
    adf2dms_heavy_state_init(&encoder_state.heavy_state);
    encoder_state.heavy_mode = ADF2DMS_MODE_NOCOMP;
    adf2dms_medium_state_init(&encoder_state.medium_state);
    adf2dms_quick_state_init(&encoder_state.quick_state);
    info_bits = INFO_BITS_NONE;
    source_mtime = 0u;
    total_packed_size = 0u;
    total_unpacked_size = 0u;
    total_cylinders = 0u;
    processed_cylinders = 0u;
    show_status_output = !options->dry_run && !options->verbose;
    memset(zero_track, 0, sizeof(zero_track));

    if (result != NULL) {
        result->input_size = 0u;
        result->output_size = 0u;
    }

    if (!read_file_to_buffer(options->input_path, &input_data, error,
                             error_size)) {
        goto fail;
    }

    if (!validate_input_size(input_data.length, error, error_size)) {
        goto fail;
    }

    total_cylinders = input_data.length / ADF2DMS_TRACK_LENGTH;

    if (!adf2dms_analyze_adf_cylinder_usage(input_data.data, input_data.length,
                                            options->nozero, &cylinder_usage,
                                            error, error_size)) {
        goto fail;
    }

    if (cylinder_usage.set_nozero) {
        info_bits |= INFO_BITS_NOZERO;
        if ((show_status_output || options->verbose)
            && cylinder_usage.reason[0] != '\0') {
            print_nozero_reason(cylinder_usage.reason);
        }
    }

    if (!get_file_modification_time(options->input_path, &source_mtime, error,
                                    error_size)) {
        goto fail;
    }

    if (options->banner_path != NULL) {
        if (!read_file_to_buffer(options->banner_path, &banner_data, error,
                                 error_size)) {
            goto fail;
        }
        info_bits |= INFO_BITS_BANNER;
    }

    if (options->fileid_path != NULL) {
        if (!read_file_to_buffer(options->fileid_path, &fileid_data, error,
                                 error_size)) {
            goto fail;
        }
        info_bits |= INFO_BITS_FILE_ID_DIZ;
    }

    start_time = time(NULL);
    if (show_status_output) {
        print_progress(options, 0u, total_cylinders);
    } else if (options->verbose) {
        print_verbose_table_header();
    }

    if (options->banner_path != NULL
        && !append_special_track(
            &banner_track, banner_data.data, banner_data.length,
            SPECIAL_TRACK_BANNER, options->mode, &encoder_state,
            &total_packed_size, &total_unpacked_size, error, error_size)) {
        goto fail;
    }

    /* ---- Main cylinder loop -----------------------------------------------
     */
    cylinder_index = 0u;
    while (cylinder_index < total_cylinders) {
        if (is_heavy_mode(options->mode)) {
            /* ---- HEAVY batch path
             * -------------------------------------------- */
            size_t batch_count;
            size_t actual_batch_count;
            size_t batch_index;
            bool zero_filled_array[HEAVY_BATCH_SIZE];
            PackedBlockInfo batch_block_infos[HEAVY_BATCH_SIZE];

            batch_count = total_cylinders - cylinder_index;
            if (batch_count > HEAVY_BATCH_SIZE) {
                batch_count = HEAVY_BATCH_SIZE;
            }

            for (batch_index = 0u; batch_index < batch_count; ++batch_index) {
                size_t cyl = cylinder_index + batch_index;
                zero_filled_array[batch_index]
                    = !cylinder_usage.used_cylinders[cyl];

                if (zero_filled_array[batch_index] && show_status_output) {
                    print_unused_cylinder((uint16_t)cyl);
                }
            }

            if (stats.track_count + (uint16_t)batch_count > UINT16_MAX) {
                set_error_message(error, error_size,
                                  "Too many cylinders for DMS header");
                goto fail;
            }

            if (!append_heavy_batch(
                    &payload, options->mode, input_data.data, cylinder_index,
                    batch_count, zero_filled_array, &stats,
                    &encoder_state.heavy_state, options, batch_block_infos,
                    &actual_batch_count, error, error_size)) {
                goto fail;
            }

            if (options->verbose) {
                for (batch_index = 0u; batch_index < actual_batch_count;
                     ++batch_index) {
                    print_verbose_cylinder(
                        (uint16_t)(cylinder_index + batch_index),
                        &batch_block_infos[batch_index],
                        zero_filled_array[batch_index]);
                }
            }

            processed_cylinders += actual_batch_count;
            cylinder_index += actual_batch_count;

        } else {
            /* ---- Non-HEAVY per-cylinder path
             * ---------------------------------- */
            PackedBlockInfo cylinder_info;
            uint16_t track_number;
            const uint8_t* track_data;
            bool zero_filled;

            memset(&cylinder_info, 0, sizeof(cylinder_info));
            zero_filled = !cylinder_usage.used_cylinders[cylinder_index];

            if (zero_filled && show_status_output) {
                print_unused_cylinder((uint16_t)cylinder_index);
            }

            track_number = (uint16_t)cylinder_index;
            track_data = input_data.data
                         + ((size_t)track_number * ADF2DMS_TRACK_LENGTH);
            if (zero_filled) {
                track_data = zero_track;
            }

            if (stats.track_count == UINT16_MAX) {
                set_error_message(error, error_size,
                                  "Too many cylinders for DMS header");
                goto fail;
            }

            if (!append_track(&payload, track_data, track_number, options->mode,
                              &stats, &encoder_state, &cylinder_info, error,
                              error_size)) {
                goto fail;
            }

            if (options->verbose) {
                print_verbose_cylinder((uint16_t)cylinder_index, &cylinder_info,
                                       zero_filled);
            }

            processed_cylinders += 1u;
            cylinder_index += 1u;
        }

        if (!options->verbose && show_status_output) {
            print_progress(options, processed_cylinders, total_cylinders);
        }
    }

    if (options->verbose) {
        print_verbose_table_border();
    }

    if (stats.track_count == 0u) {
        set_error_message(error, error_size,
                          "Input file did not contain any cylinders");
        goto fail;
    }

    total_packed_size += stats.total_packed_size;
    total_unpacked_size += stats.total_unpacked_size;

    if (!append_file_header(&archive, &stats, source_mtime,
                            elapsed_seconds(start_time), options->mode,
                            total_packed_size, total_unpacked_size, info_bits,
                            error, error_size)) {
        goto fail;
    }

    if (banner_track.length > 0u
        && !byte_buffer_append(&archive, banner_track.data,
                               banner_track.length)) {
        set_error_message(error, error_size,
                          "Out of memory while assembling banner track");
        goto fail;
    }

    if (!byte_buffer_append(&archive, payload.data, payload.length)) {
        set_error_message(error, error_size,
                          "Out of memory while assembling archive");
        goto fail;
    }

    if (options->fileid_path != NULL
        && !append_special_track(&archive, fileid_data.data, fileid_data.length,
                                 SPECIAL_TRACK_FILE_ID_DIZ, ADF2DMS_MODE_NOCOMP,
                                 &encoder_state, NULL, NULL, error,
                                 error_size)) {
        goto fail;
    }

    if (!options->dry_run) {
        if (options->output_path == NULL) {
            set_error_message(error, error_size, "Missing output path");
            goto fail;
        }

        if (!write_buffer_to_file(options->output_path, archive.data,
                                  archive.length, error, error_size)) {
            goto fail;
        }
    }

    if (total_cylinders > 0u && show_status_output) {
        printf("\n");
    }

    if (result != NULL) {
        result->input_size = input_data.length;
        result->output_size = archive.length;
    }

    byte_buffer_free(&input_data);
    byte_buffer_free(&fileid_data);
    byte_buffer_free(&banner_data);
    byte_buffer_free(&banner_track);
    byte_buffer_free(&payload);
    byte_buffer_free(&archive);
    adf2dms_cylinder_usage_free(&cylinder_usage);
    return true;

fail:
    if (total_cylinders > 0u && show_status_output) {
        printf("\n");
    }
    byte_buffer_free(&input_data);
    byte_buffer_free(&fileid_data);
    byte_buffer_free(&banner_data);
    byte_buffer_free(&banner_track);
    byte_buffer_free(&payload);
    byte_buffer_free(&archive);
    adf2dms_cylinder_usage_free(&cylinder_usage);
    return false;
}

void adf2dms_cleanup_runtime(void) {
    adf2dms_deep_cleanup();
    adf2dms_medium_cleanup();
}
