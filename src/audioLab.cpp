#include "audioLab.h"
#include <Preferences.h>
#include "fl/audio/input.h"
#include "fl/audio/audio_processor.h"

std::atomic<int> labEngine{0}, labEngineChoice{0}, labLayers{31}, labGain{100}, labDecay{65}, labSpeed{50};
namespace {
fl::shared_ptr<fl::audio::Processor> nativeAudio;
bool nativeStarted = false;
float bass=0, mid=0, treble=0, pulse=0, snare=0, hat=0;
float clockTime=0, previousBass=0;
uint32_t lastEvent=0;
float clamp01(float x) { return fminf(1.f,fmaxf(0.f,x)); }
}
void loadAudioLabEngine() {
  Preferences prefs;
  int saved = 0;
  if(prefs.begin("audio-lab",true)){saved = prefs.getInt("engine",0)==1;prefs.end();}
  labEngineChoice.store(saved);
  labEngine.store(saved);
  Serial.printf("audio engine: %s\n", labEngine.load() ? "fastled" : "legacy");
}
void saveAudioLabEngine(int engine) {
  const int saved = engine==1;
  Preferences prefs;
  if(prefs.begin("audio-lab",false)){prefs.putInt("engine",saved);prefs.end();}
  // The running engine stays as it was at boot. The page shows this saved choice.
  labEngineChoice.store(saved);
}
AudioFrame nativeLabFrame() {
  AudioFrame f;
  f.level=clamp01(fmaxf(bass,fmaxf(mid,treble)));
  for(int i=0;i<16;++i) f.bands[i]=i<4?bass:i<11?mid:treble;
  return f;
}
void setupAudioLab() {
  // The INMP441 is already read by the 32-bit legacy driver. FastLED's own
  // I2S input clocks that mic as 16-bit and was never pumped, so it held the
  // port and the meter went dead. Detectors run on the samples we already have.
  nativeAudio = fl::make_shared<fl::audio::Processor>();
  if (!nativeAudio) {labEngine.store(0);return;}
  nativeAudio->setSampleRate(16000);
  nativeAudio->onBeat([](){pulse=1;});
  nativeAudio->onKick([](){pulse=1;});
  nativeAudio->onSnare([](){snare=1;});
  nativeAudio->onHiHat([](){hat=1;});
  nativeStarted=true;
  Serial.println("audio engine: fastled detectors on legacy mic");
}
void feedAudioLab(const int32_t* words, unsigned count) {
  if (!nativeStarted || !nativeAudio || !words || !count) return;
  if (count > 512) count = 512;
  fl::i16 samples[512];
  for (unsigned i = 0; i < count; ++i) samples[i] = fl::i16(words[i] >> 16);
  nativeAudio->update(fl::audio::Sample(fl::span<const fl::i16>(samples, count), millis()));
}
void renderAudioLab(int selected, const AudioFrame& legacy, uint32_t elapsed, bool entering) {
  const float dt=fminf(.15f,elapsed*.001f);
  const float gain=labGain.load()*.01f;
  const int layers=selected==35?labLayers.load():selected==36?30:5;
  bass=(legacy.bands[0]+legacy.bands[1]+legacy.bands[2])/3;
  mid=(legacy.bands[5]+legacy.bands[6]+legacy.bands[7])/3;
  treble=(legacy.bands[12]+legacy.bands[13]+legacy.bands[14])/3;
  if(bass-previousBass>.12f && millis()-lastEvent>160){pulse=1;lastEvent=millis();}
  if(treble>.5f){hat=fmaxf(hat,treble);snare=fmaxf(snare,treble*.6f);}
  previousBass=bass;
  if(entering){fill_solid(leds,NUM_LEDS,CRGB::Black);clockTime=0;}
  clockTime+=dt*(.2f+labSpeed.load()*.04f);
  const float decay=expf(-dt*(1.f+labDecay.load()*.15f));
  const float lo=clamp01(bass*gain),mi=clamp01(mid*gain),hi=clamp01(treble*gain);
  for(int i=0;i<NUM_LEDS;++i){
    SpatialPoint p;
    bool mapped=spatialPoint(i,p)&&p.valid();
    float y=mapped?p.height():float(i)/(NUM_LEDS-1);
    float a=mapped?p.angle/65536.f:float(i%23)/23;
    CRGB c=CRGB::Black;
    if(layers&1){
      float w=.5f+.5f*sinf(y*13+a*6.283f-clockTime*2);
      c+=CHSV(uint8_t(100+mi*90+w*40+clockTime*8),230,uint8_t(255*clamp01((lo*.6f+mi*.4f)*w)));
    }
    if(layers&2){
      float ring=clamp01(1-fabsf(y-(1-pulse))/.13f)*pulse;
      c+=CHSV(uint8_t(10+clockTime*20),240,uint8_t(255*clamp01(ring*gain)));
    }
    if(layers&4){
      float w=.5f+.5f*sinf(a*12.566f+y*8-clockTime*3);
      c+=CHSV(uint8_t(160+hi*65),220,uint8_t(180*hi*w));
    }
    if((layers&8)&&random8()<uint8_t(55*clamp01(snare*gain))) c+=CRGB::White;
    if((layers&16)&&random8()<uint8_t(35*clamp01(hat*gain))) c+=CRGB(80,180,255);
    leds[i]=c;
  }
  pulse*=decay;snare*=decay;hat*=decay;
}
