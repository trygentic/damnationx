#pragma once

namespace devilution::usage_metrics {

/**
 * Anonymous usage statistics (docs/privacy.md, schema in tools/lobby/src/usage.rs).
 *
 * Started from the Unrest launcher after the player accepted its Terms of Service (UNREST_TERMS_ACCEPTED
 * and UNREST_USAGE_INSTALL_ID, usage_terms.hpp), statistics are on, the game does not ask, the Settings
 * toggle is locked on and batches carry Unrest's install id. Started any other way, nothing is recorded
 * or sent unless the player answered the current consent question and said yes there or turned on
 * Settings > Network > Share Usage Statistics. Bots and automated runs never send, Unrest or not.
 * Events carry a random install id, the version, the codebase, the platform, session
 * times, the game mode and whether the Awaken ally is on. Statistics from this DevilutionX-based
 * build are used only to find and fix bugs.
 * Batches go to the lobby service off the main thread (native) or as a fire-and-forget
 * fetch (browser); a failed batch is dropped. All calls are made from the main thread.
 */

/** Asks whether to share usage statistics on the first run, and again when the consent version
 * rises. Under Unrest's terms it never asks and locks the Settings toggle on instead. Needs the menu
 * UI initialized. */
void AskConsentIfNeeded();
/** Records one app start. */
void AppStarted();
/** A game started: the level is loaded and the Awaken solo party (if any) has spawned. */
void GameStarted();
/** Once per game loop iteration: ally changes, heartbeats and periodic sends. Cheap. */
void Tick();
/** The game loop ended (back to the menu or quitting). */
void GameEnded();
/** Sends what is left, waits briefly for it, then ends the request in flight and the sender thread
 * before the process exits. */
void Shutdown();

} // namespace devilution::usage_metrics
