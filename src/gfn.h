#pragma once

// Signs in (or renews the saved login), creates a session, waits through the queue, connects the NVST signalling
// WebSocket, answers the offer and receives the stream over ICE and DTLS-SRTP for a while, then ends the session.
// Runs on the worker thread.
void GfnRun();
