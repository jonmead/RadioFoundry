// SPDX-License-Identifier: MIT
// Copyright (c) 2026 The RadioFoundry Authors
// DM-32UV debug link view keys (the `board` section, docs/spec/debuglink.md 3.7; key list in
// docs/spec/hardware-dm32.md 9): what a HIL test needs to see of the speaker path and the receiver
#include "config.h"
#if CONFIG_DEBUGLINK	// the whole file
#include "dm32.h"
#include "radio/fm_signaling.h"
#include "debuglink/dl_fmt.h"

bool dm32_view_line(uint8_t i, char *buf, uint8_t len)
{
	switch (i) {
	case 0:		// who keeps the speaker amplifier on (dm32_amp_users): 0 while nothing plays
		dl_fmt(buf, len, "amp_users=0x%02x", (unsigned)dm32_amp_users());
		return true;
	case 1: {	// the FD6818's receive gain word in force (0x13, hardware-dm32.md 8.4), read from the chip
		uint32_t v = 0;
		if (!dm32_chip_reg(0, 0, 0x13, &v, false)) {
			return false;
		}
		dl_fmt(buf, len, "rx_gain=0x%04x", (unsigned)v);
		return true;
	}
#if CONFIG_FM_SIGNALING
	case 2: dl_fmt(buf, len, "fm_reader=%u", (unsigned)fm_sig_stats()->active); return true;
	case 3: dl_fmt(buf, len, "fm_blocks=%u", (unsigned)fm_sig_stats()->blocks); return true;
	case 4: dl_fmt(buf, len, "fm_gaps=%u", (unsigned)fm_sig_stats()->gaps); return true;
	case 5: dl_fmt(buf, len, "mdc_sync=%u", (unsigned)fm_sig_stats()->syncs); return true;
	case 6: dl_fmt(buf, len, "mdc_valid=%u", (unsigned)fm_sig_stats()->valid); return true;
	case 7: dl_fmt(buf, len, "pl_tails=%u", (unsigned)fm_sig_stats()->tails); return true;
	case 8: dl_fmt(buf, len, "fm_muted=%u", (unsigned)fm_sig_stats()->muted); return true;
	case 9: dl_fmt(buf, len, "last_tx_pl=0x%08x", (unsigned)dm32_last_tx_pl()); return true;
#endif
	default:
		return false;
	}
}

#endif
