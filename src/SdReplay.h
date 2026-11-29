#pragma once

// Called once at boot. A true result selects SD replay for this boot.
bool sdReplayBegin();
// Called by the CAN decoder task. File data goes straight to the decoder.
void sdReplayPoll();
