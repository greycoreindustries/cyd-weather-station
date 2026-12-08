// =====================================================================
//  secrets.example.h  ->  copy to secrets.h in this same folder and fill it in.
//  secrets.h is git-ignored. Never commit real keys.
// =====================================================================
#pragma once

// ---- Grok Bot "ask" button ------------------------------------------
// Grok Bot app -> the bot -> Routines -> "ESP32 desk buddy: Grok Bot"
// webhook routine -> copy the *webhook URL* and the *sender key* and paste them here.
#define GROK_WEBHOOK         "PASTE_GROK_BOT_WEBHOOK_URL_HERE"
#define GROKBOT_SENDER_KEY   "PASTE_GROKBOT_SENDER_KEY_HERE"

// Replies come back on this ntfy topic (same one the desk buddy uses).
// Treat the topic name like a password: anyone who knows it can read it.
#define NTFY_SERVER  "https://ntfy.sh"
#define NTFY_TOPIC   "PASTE_NTFY_TOPIC_HERE"

// ---- NASA api.nasa.gov key (DONKI CME data) --------------------------
// DEMO_KEY works but is limited to 30 requests/hour and 50/day per IP.
// A free personal key (https://api.nasa.gov) raises that to 1000/hour.
#define NASA_API_KEY "DEMO_KEY"

// ---- Contact for the User-Agent header -------------------------------
// api.weather.gov asks every client to identify itself with a contact
// (email or website) so they can reach you if something misbehaves.
#define UA_CONTACT   "greycoreindustries@example.com"
