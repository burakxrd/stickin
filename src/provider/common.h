//
// Field layout of the USB key tile.
//
// Based on the Microsoft SampleV2CredentialProvider. The sample's demo
// fields (checkbox, combobox, edit text, command links) were removed.

#pragma once
#include "helpers.h"

enum SAMPLE_FIELD_ID
{
    SFI_TILEIMAGE     = 0,
    SFI_LABEL         = 1,
    SFI_LARGE_TEXT    = 2,
    SFI_STATUS_TEXT   = 3,
    SFI_SUBMIT_BUTTON = 4,
    SFI_NUM_FIELDS    = 5,
};

struct FIELD_STATE_PAIR
{
    CREDENTIAL_PROVIDER_FIELD_STATE cpfs;
    CREDENTIAL_PROVIDER_FIELD_INTERACTIVE_STATE cpfis;
};

static const FIELD_STATE_PAIR s_rgFieldStatePairs[] =
{
    { CPFS_DISPLAY_IN_BOTH,          CPFIS_NONE },  // SFI_TILEIMAGE
    { CPFS_HIDDEN,                   CPFIS_NONE },  // SFI_LABEL
    { CPFS_DISPLAY_IN_BOTH,          CPFIS_NONE },  // SFI_LARGE_TEXT
    { CPFS_DISPLAY_IN_SELECTED_TILE, CPFIS_NONE },  // SFI_STATUS_TEXT
    // Focused so Enter or Space signs in when the curtain was lifted before
    // the tile loaded (no autologon then: see SetSelected).
    { CPFS_DISPLAY_IN_SELECTED_TILE, CPFIS_FOCUSED },  // SFI_SUBMIT_BUTTON
};

static const CREDENTIAL_PROVIDER_FIELD_DESCRIPTOR s_rgCredProvFieldDescriptors[] =
{
    { SFI_TILEIMAGE,     CPFT_TILE_IMAGE,    L"Image",       CPFG_CREDENTIAL_PROVIDER_LOGO  },
    { SFI_LABEL,         CPFT_SMALL_TEXT,    L"Tooltip",     CPFG_CREDENTIAL_PROVIDER_LABEL },
    { SFI_LARGE_TEXT,    CPFT_LARGE_TEXT,    L"Title"                                       },
    { SFI_STATUS_TEXT,   CPFT_SMALL_TEXT,    L"Status"                                      },
    { SFI_SUBMIT_BUTTON, CPFT_SUBMIT_BUTTON, L"Submit"                                      },
};

static_assert(ARRAYSIZE(s_rgFieldStatePairs) == SFI_NUM_FIELDS, "field state table size");
static_assert(ARRAYSIZE(s_rgCredProvFieldDescriptors) == SFI_NUM_FIELDS, "field descriptor table size");
