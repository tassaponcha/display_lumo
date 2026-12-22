#pragma once
// เครื่องเล่นเสียง: wav (PCM 16 บิต) + mp3 (libhelix) + beep ในตัว
// ทำงานใน audio task เดียว — ที่อื่นสั่งผ่าน audioPost() เท่านั้น
// ต้องเรียก initAudio() (hal/audio.hpp) ใน setup() ก่อน แล้วค่อย audioEngineStart()
#include <Arduino.h>
#include <SD_MMC.h>
#include "esp_task_wdt.h"
#include "MP3DecoderHelix.h"
#include "app_config.h"
#include "hal/storage.hpp"
#include "hal/log.hpp"
#include "hal/audio.hpp"
#include "hal/audio_cmd.hpp"

struct PlayCtx {
  int32_t  gain = 0;           // Q8: 256 = เต็ม
  bool     loop = false;
  bool     fail = false;       // ไฟล์/ดีโค้ดเดอร์มีปัญหา -> ใช้ beep สำรอง
  bool     preempt = false;    // มีคำสั่งใหม่เข้าคิว
  uint32_t stopSeq0 = 0;
  bool     outOn = false;      // I2S + amp เปิดอยู่
  uint32_t rate = 0;
  AudioCmd pending;
  bool     hasPending = false;
};
inline PlayCtx g_pc;
inline uint32_t g_i2sRate = AUDIO_SAMPLE_RATE;      // sample rate ที่ตั้งไว้ใน channel ตอนนี้
inline libhelix::MP3DecoderHelix g_mp3;

inline bool audioAborted() { return g_pc.preempt || g_audioStopSeq != g_pc.stopSeq0; }

// ดึงคำสั่งใหม่จากคิว (ไม่บล็อก) — STOP หรือคำสั่งเล่นใหม่ จะทำให้เพลงปัจจุบันหยุด
inline void audioPoll() {
  AudioCmd c;
  while (xQueueReceive(g_audioQ, &c, 0) == pdTRUE) {
    g_pc.preempt = true;
    if (c.type != AC_STOP) { g_pc.pending = c; g_pc.hasPending = true; }
    else g_pc.hasPending = false;
  }
}

inline bool rateOk(uint32_t r) {
  static const uint32_t ok[] = {8000, 11025, 12000, 16000, 22050, 24000, 32000, 44100, 48000};
  for (uint32_t v : ok) if (v == r) return true;
  return false;
}

// ---------- เอาต์พุต I2S ----------
inline bool outWrite(const int16_t* st, size_t frames) {
  size_t bytes = frames * 4, done = 0;
  const uint8_t* p = (const uint8_t*)st;
  while (done < bytes) {
    size_t w = 0;
    esp_err_t e = i2s_channel_write(g_i2s_tx, p + done, bytes - done, &w, 1000);
    done += w;
    if (e != ESP_OK && w == 0) return false;
  }
  return true;
}

// เปิดเอาต์พุตที่ sample rate นี้ (MCLK = 256 x fs เสมอ ค่า ES8311 เดิมจึงใช้ได้ทุกอัตรา)
inline bool outStart(uint32_t rate) {
  if (g_pc.outOn) { amp(false); i2s_channel_disable(g_i2s_tx); g_pc.outOn = false; }
  if (rate != g_i2sRate) {
    i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(rate);
    clk.mclk_multiple = I2S_MCLK_MULTIPLE_256;
    if (i2s_channel_reconfig_std_clock(g_i2s_tx, &clk) != ESP_OK) {
      logI("AUDIO", "cannot switch I2S to %u Hz", (unsigned)rate);
      return false;
    }
    g_i2sRate = rate;
  }
  if (i2s_channel_enable(g_i2s_tx) != ESP_OK) return false;
  delay(20);                       // ให้ codec จับ MCLK
  amp(true);
  delay(10);
  g_pc.outOn = true;
  g_pc.rate = rate;
  logD("AUDIO", "output %u Hz", (unsigned)rate);
  return true;
}

inline void outStop() {
  if (!g_pc.outOn) return;
  int16_t z[160 * 2] = {0};
  outWrite(z, 160);                // เงียบ ~10 ms กันเสียงป๊อป
  amp(false);
  i2s_channel_disable(g_i2s_tx);
  g_pc.outOn = false;
}

inline bool outSilence(uint32_t ms) {
  static int16_t z[256 * 2];
  uint32_t total = g_pc.rate * ms / 1000;
  while (total) {
    audioPoll();
    if (audioAborted()) return false;
    uint32_t n = total > 256 ? 256 : total;
    if (!outWrite(z, n)) return false;
    total -= n;
  }
  return true;
}

// แปลง PCM 16 บิต (mono/stereo) -> stereo พร้อมคุมความดัง
inline bool outPcm(const int16_t* in, int nch, size_t frames) {
  static int16_t tmp[256 * 2];
  while (frames) {
    size_t n = frames > 256 ? 256 : frames;
    for (size_t i = 0; i < n; i++) {
      int32_t l = in[i * nch];
      int32_t r = nch > 1 ? in[i * nch + 1] : l;
      tmp[2 * i]     = (int16_t)((l * g_pc.gain) >> 8);
      tmp[2 * i + 1] = (int16_t)((r * g_pc.gain) >> 8);
    }
    if (!outWrite(tmp, n)) return false;
    in += n * nch;
    frames -= n;
    if (audioAborted()) return true;
  }
  return true;
}

// ---------- beep ในตัว ----------
inline bool genTone(float hz, uint32_t ms) {
  const int N = 128;
  int16_t b[N * 2];
  uint32_t total = g_pc.rate * ms / 1000, n = 0;
  float ph = 0, st = 2.0f * (float)M_PI * hz / g_pc.rate;
  const uint32_t fade = g_pc.rate / 200;           // 5 ms
  int32_t A = (16000 * g_pc.gain) >> 8;
  while (n < total) {
    audioPoll();
    if (audioAborted()) return false;
    int c = (total - n < (uint32_t)N) ? (int)(total - n) : N;
    for (int i = 0; i < c; i++) {
      uint32_t pos = n + i;
      float env = 1.0f;
      if (pos < fade) env = (float)pos / fade;
      else if (total - pos < fade) env = (float)(total - pos) / fade;
      int16_t s = (int16_t)(sinf(ph) * A * env);
      b[2 * i] = s; b[2 * i + 1] = s;
      ph += st;
    }
    if (!outWrite(b, c)) return false;
    n += c;
    esp_task_wdt_reset();
  }
  return true;
}

inline void playBeep() {
  if (!outStart(16000)) return;
  do {
    for (int i = 0; i < 4; i++) {
      if (!genTone(1800, 120)) return;
      if (!outSilence(80)) return;
    }
    if (!outSilence(g_pc.loop ? 700 : 100)) return;
  } while (g_pc.loop);
}

// ---------- อ่านไฟล์จาก SD (ล็อกเฉพาะตอนอ่านแต่ละก้อน) ----------
inline bool openAudioFile(const char* path, File& f) {
  if (!g_sdOk || !sdLock(2000)) return false;
  f = SD_MMC.open(path, FILE_READ);
  bool ok = f && !f.isDirectory();
  sdUnlock();
  return ok;
}

inline bool sdSeek(File& f, uint32_t pos) {
  if (!sdLock(1000)) return false;
  bool ok = f.seek(pos);
  sdUnlock();
  return ok;
}

inline int sdRead(File& f, uint8_t* b, size_t n) {
  for (int t = 0; t < 5; t++) {
    if (sdLock(300)) { int r = (int)f.read(b, n); sdUnlock(); return r; }
    if (audioAborted()) return -1;
  }
  return -1;
}

// ---------- WAV ----------
struct WavInfo { uint32_t rate = 0; uint16_t ch = 0, bits = 0; uint32_t dataPos = 0, dataLen = 0; };

inline bool wavParse(File& f, WavInfo& w) {
  if (!sdLock(2000)) return false;
  bool ok = false;
  uint8_t h[12];
  f.seek(0);
  if (f.read(h, 12) == 12 && !memcmp(h, "RIFF", 4) && !memcmp(h + 8, "WAVE", 4)) {
    bool haveFmt = false;
    for (int guard = 0; guard < 32; guard++) {
      uint8_t ck[8];
      if (f.read(ck, 8) != 8) break;
      uint32_t sz = ck[4] | (ck[5] << 8) | (ck[6] << 16) | ((uint32_t)ck[7] << 24);
      if (!memcmp(ck, "fmt ", 4)) {
        uint8_t fm[16];
        if (sz < 16 || f.read(fm, 16) != 16) break;
        uint16_t tag = fm[0] | (fm[1] << 8);
        w.ch   = fm[2] | (fm[3] << 8);
        w.rate = fm[4] | (fm[5] << 8) | (fm[6] << 16) | ((uint32_t)fm[7] << 24);
        w.bits = fm[14] | (fm[15] << 8);
        if (tag != 1 && tag != 0xFFFE) break;           // PCM หรือ extensible เท่านั้น
        haveFmt = true;
        uint32_t rest = (sz - 16) + (sz & 1);
        if (rest) f.seek(f.position() + rest);
      } else if (!memcmp(ck, "data", 4)) {
        if (!haveFmt) break;
        w.dataPos = f.position();
        uint32_t avail = (uint32_t)f.size() - w.dataPos;
        w.dataLen = sz > avail ? avail : sz;              // กันขนาดใน header ผิด
        ok = true;
        break;
      } else {
        f.seek(f.position() + sz + (sz & 1));
      }
    }
  }
  sdUnlock();
  return ok && (w.ch == 1 || w.ch == 2) && w.bits == 16 && rateOk(w.rate) && w.dataLen >= 4;
}

inline bool playWav(File& f) {
  WavInfo w;
  if (!wavParse(f, w)) {
    logI("AUDIO", "unsupported WAV (need 16-bit PCM, mono/stereo, standard sample rate)");
    return false;
  }
  if (!outStart(w.rate)) return false;
  alignas(4) static uint8_t buf[2048];
  do {
    uint32_t left = w.dataLen;
    if (!sdSeek(f, w.dataPos)) return false;
    while (left > 0) {
      audioPoll();
      if (audioAborted()) return true;
      esp_task_wdt_reset();
      size_t want = left < sizeof(buf) ? left : sizeof(buf);
      int r = sdRead(f, buf, want);
      if (r < 0) return audioAborted();
      if (r == 0) break;
      if (!outPcm((const int16_t*)buf, w.ch, r / (w.ch * 2))) return false;
      left -= r;
    }
    if (g_pc.loop && !outSilence(400)) return audioAborted();
  } while (g_pc.loop && !audioAborted());
  return true;
}

// ---------- MP3 ----------
inline void mp3Data(MP3FrameInfo& info, short* pcm, size_t len, void*) {
  if (audioAborted() || g_pc.fail) return;
  int ch = info.nChans;
  if (ch < 1 || ch > 2) { g_pc.fail = true; return; }
  uint32_t rate = (uint32_t)info.samprate;
  if (!g_pc.outOn || rate != g_pc.rate) {
    if (!rateOk(rate) || !outStart(rate)) {
      logI("AUDIO", "mp3 sample rate %u Hz not supported", (unsigned)rate);
      g_pc.fail = true;
      return;
    }
  }
  if (!outPcm(pcm, ch, len / ch)) g_pc.fail = true;
}

inline bool playMp3(File& f) {
  g_mp3.setDataCallback(mp3Data);
  alignas(4) static uint8_t buf[2048];
  if (!sdSeek(f, 0)) return false;
  do {
    if (!g_mp3.begin()) { logI("AUDIO", "mp3 decoder init failed (out of memory?)"); return false; }
    for (;;) {
      audioPoll();
      if (audioAborted()) { g_mp3.end(); return true; }
      if (g_pc.fail) { g_mp3.end(); return false; }
      esp_task_wdt_reset();
      int r = sdRead(f, buf, sizeof(buf));
      if (r < 0) { g_mp3.end(); return audioAborted(); }
      if (r == 0) break;
      g_mp3.write(buf, r);
    }
    g_mp3.end();                                   // ถอดรหัสส่วนท้ายที่ค้างอยู่
    if (!g_pc.outOn) { logI("AUDIO", "no mp3 audio found in file"); return false; }
    if (g_pc.loop && !audioAborted()) {
      if (!outSilence(400) || !sdSeek(f, 0)) return audioAborted();
    }
  } while (g_pc.loop && !audioAborted());
  return true;
}

inline bool playFileCmd(const char* path) {
  File f;
  if (!openAudioFile(path, f)) { logI("AUDIO", "cannot open %s", path); return false; }
  String p = path;
  p.toLowerCase();
  bool r = false;
  if (p.endsWith(".wav")) r = playWav(f);
  else if (p.endsWith(".mp3")) r = playMp3(f);
  else logI("AUDIO", "unsupported file type: %s", path);
  f.close();
  return r;
}

// ---------- ตัวควบคุม ----------
inline void audioRun(const AudioCmd& cmd) {
  g_pc.gain = (int32_t)cmd.volume * cmd.volume * 256 / 10000;     // โค้งกำลังสอง
  g_pc.loop = cmd.loop;
  g_pc.fail = false;
  g_pc.preempt = false;
  g_pc.hasPending = false;
  g_pc.stopSeq0 = g_audioStopSeq;
  g_pc.outOn = false;
  g_audioBusy = true;

  bool done = false;
  if (cmd.type == AC_PLAY_FILE) {
    logI("AUDIO", "play %s vol=%u loop=%d", cmd.path, (unsigned)cmd.volume, (int)cmd.loop);
    done = playFileCmd(cmd.path);
  }
  if (!done && !audioAborted()) {                                  // beep หรือไฟล์เล่นไม่ได้
    if (cmd.type == AC_PLAY_FILE) logI("AUDIO", "falling back to built-in beep");
    g_pc.fail = false;
    playBeep();
  }
  outStop();
  g_audioBusy = false;
}

inline void audioTask(void*) {
  esp_task_wdt_add(nullptr);
  g_audioReady = true;
  logI("AUDIO", "engine ready (mp3 + wav + beep)");
  AudioCmd cmd;
  for (;;) {
    esp_task_wdt_reset();
    if (xQueueReceive(g_audioQ, &cmd, pdMS_TO_TICKS(200)) != pdTRUE) continue;
    for (;;) {
      if (cmd.type == AC_STOP) break;
      audioRun(cmd);
      if (!g_pc.hasPending) break;
      cmd = g_pc.pending;
    }
  }
}

inline void audioEngineStart() {
  if (!g_audio_ok) { logI("AUDIO", "codec not ready - audio engine disabled"); return; }
  g_audioQ = xQueueCreate(8, sizeof(AudioCmd));
  g_audio_ok = g_audioQ != nullptr;
  if (!g_audioQ) return;
  g_mp3.setDataCallback(mp3Data);
  xTaskCreatePinnedToCore(audioTask, "audio", 12288, nullptr, PRIO_AUDIO, nullptr, CORE_APP);
}