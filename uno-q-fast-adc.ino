// Gap-free analog capture on the Arduino UNO Q: A0 and A1 at 67.5 kHz each.
// ADC1 scans the pins without pause and the DMA controller writes every result into a ring
// buffer. loop() hands the new samples to process() and reports the rate once a second.

#include <Arduino_RouterBridge.h>  // Serial on the UNO Q
#include <stm32u5xx.h>             // register names, shipped with the core

// ---- Settings ----
const int PINS[] = {A0, A1};  // up to six of A0 to A5, scanned in this order
const int OVERSAMPLE = 3;     // 0 to 10: each result averages 2^3 = 8 conversions; 0 = off
const int SAMPLE_TIME = 3;    // 0 to 7: 5, 6, 12, 20, 36, 68, 391 or 814 ADC clocks
const bool DAC_TEST = false;  // true: drive A0 to 1/4 and A1 to 3/4 of 3.3 V. NOTHING may be wired to them!
static_assert(OVERSAMPLE >= 0 && OVERSAMPLE <= 10, "OVERSAMPLE must be 0 to 10");
static_assert(SAMPLE_TIME >= 0 && SAMPLE_TIME <= 7, "SAMPLE_TIME must be 0 to 7");

const int CHANNELS = sizeof(PINS) / sizeof(PINS[0]);
const uint32_t RING = 24000;  // samples; divides by 1 to 6 channels, and one DMA block holds at most 65,535 bytes

const uint8_t ADC_INPUT[] = {9, 10, 11, 12, 2, 1};  // A0 to A5 on ADC1
const uint16_t SAMPLE_CLOCKS[] = {5, 6, 12, 20, 36, 68, 391, 814};
// The ADC runs at a quarter of the 160 MHz CPU clock; a 14-bit conversion takes 17 clocks after sampling.
const uint32_t CPU_HZ = 160000000;
const uint32_t CYCLES_PER_SAMPLE = 4 * (SAMPLE_CLOCKS[SAMPLE_TIME] + 17) << OVERSAMPLE;

static uint16_t ring[RING];
static uint32_t dmaNode[3] __attribute__((aligned(4)));
static DMA_Channel_TypeDef *const dma = GPDMA1_Channel4;

static uint64_t cycles, taken, dropped;  // since the start: CPU cycles, samples given to process(), samples lost
static uint32_t lastCycle, readPos;

static uint32_t lowest[CHANNELS], highest[CHANNELS];
static uint64_t sum[CHANNELS], frameCount;

// Your code goes here. Samples are 14-bit and interleaved: x[0] is PINS[0], x[1] is PINS[1], and so on.
void process(const uint16_t *x, uint32_t frames) {
  for (uint32_t f = 0; f < frames; f++) {
    for (int c = 0; c < CHANNELS; c++) {
      uint32_t v = *x++;
      sum[c] += v;
      if (v < lowest[c]) lowest[c] = v;
      if (v > highest[c]) highest[c] = v;
    }
  }
  frameCount += frames;
}

void startCapture() {
  // Let the core power up and calibrate ADC1 and switch the pins to analog.
  analogReadResolution(14);
  for (int pin : PINS) analogRead(pin);
  if (DAC_TEST) {
    analogWriteResolution(12);
    analogWrite(DAC0, 1024);
    analogWrite(DAC1, 3072);
    delay(20);
  }

  // The core leaves its ADC interrupt on, and that would take every result before the DMA.
  ADC1->IER = 0;
  if (ADC1->CR & ADC_CR_ADSTART) {
    ADC1->CR |= ADC_CR_ADSTP;
    while (ADC1->CR & ADC_CR_ADSTP) {}
  }

  uint32_t sequence = CHANNELS - 1;
  for (int i = 0; i < CHANNELS; i++) {
    int in = ADC_INPUT[PINS[i] - A0];
    volatile uint32_t &smpr = in < 10 ? ADC1->SMPR1 : ADC1->SMPR2;
    int shift = 3 * (in % 10);
    smpr = (smpr & ~(7u << shift)) | (SAMPLE_TIME << shift);
    ADC1->PCSEL |= 1u << in;
    if (i < 4) sequence |= in << (6 + 6 * i);
    else ADC1->SQR2 = (ADC1->SQR2 & ~(0x1Fu << (6 * (i - 4)))) | (in << (6 * (i - 4)));
  }
  ADC1->SQR1 = sequence;

  uint32_t cfgr2 = ADC1->CFGR2 & ~(ADC_CFGR2_ROVSE | ADC_CFGR2_OVSS | ADC_CFGR2_OVSR);
  if (OVERSAMPLE) {
    cfgr2 |= ADC_CFGR2_ROVSE | (OVERSAMPLE << ADC_CFGR2_OVSS_Pos) | (((1u << OVERSAMPLE) - 1) << ADC_CFGR2_OVSR_Pos);
  }
  ADC1->CFGR2 = cfgr2;
  // Free-running, with a DMA request for every result. On an overrun the ADC keeps the old result and sets OVR.
  ADC1->CFGR1 = (ADC1->CFGR1 & ~(ADC_CFGR1_EXTEN | ADC_CFGR1_OVRMOD)) | ADC_CFGR1_CONT | ADC_CFGR1_DMNGT;
  ADC1->ISR = ADC_ISR_EOC | ADC_ISR_EOS | ADC_ISR_OVR;

  // A ring is a DMA block whose linked-list node points back at itself.
  dma->CCR = DMA_CCR_RESET;
  uint32_t link = ((uint32_t)dmaNode & DMA_CLLR_LA) | DMA_CLLR_UB1 | DMA_CLLR_UDA | DMA_CLLR_ULL;
  dmaNode[0] = sizeof(ring);
  dmaNode[1] = (uint32_t)ring;
  dmaNode[2] = link;
  dma->CLBAR = (uint32_t)dmaNode & 0xFFFF0000u;
  dma->CTR1 = DMA_CTR1_DINC | (1u << DMA_CTR1_SDW_LOG2_Pos) | (1u << DMA_CTR1_DDW_LOG2_Pos);  // 16-bit samples
  dma->CTR2 = 0;                                                                              // request 0 is ADC1
  dma->CBR1 = sizeof(ring);
  dma->CSAR = (uint32_t)&ADC1->DR;
  dma->CDAR = (uint32_t)ring;
  dma->CLLR = link;
  dma->CCR = DMA_CCR_EN | (2u << DMA_CCR_PRIO_Pos);

  // The clock is the CPU's cycle counter. On this chip it also counts while the CPU sleeps in delay().
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  lastCycle = DWT->CYCCNT;
  ADC1->CR |= ADC_CR_ADSTART;
}

void report() {
  static uint64_t lastCycles, lastTaken;
  double seconds = (double)(cycles - lastCycles) / CPU_HZ;
  String s = String((double)cycles / CPU_HZ, 1) + " s: ";
  s += String((taken - lastTaken) / CHANNELS / seconds, 1) + " Hz per channel, ";
  s += String((unsigned long)dropped) + " dropped of " + String((double)(taken + dropped), 0);
  if (ADC1->ISR & ADC_ISR_OVR) s += ", CONVERTER OVERRUN, press reset";
  for (int c = 0; c < CHANNELS; c++) {
    s += " | A" + String(PINS[c] - A0) + " ";
    if (frameCount) s += String((unsigned long)(sum[c] / frameCount)) + " (" + String(lowest[c]) + " to " + String(highest[c]) + ")";
    sum[c] = highest[c] = 0;
    lowest[c] = 0xFFFF;
  }
  frameCount = 0;
  lastCycles = cycles;
  lastTaken = taken;
  Serial.println(s);
}

void setup() {
  Serial.begin(115200);
  RCC->AHB1ENR |= RCC_AHB1ENR_GPDMA1EN;
  delay(1);
  if (dma->CCR & DMA_CCR_EN) {
    Serial.println("GPDMA1 channel 4 is in use: pick another");
    while (true) delay(1000);
  }
  for (int c = 0; c < CHANNELS; c++) lowest[c] = 0xFFFF;
  startCapture();
}

void loop() {
  // Where the DMA writes next, and the time.
  noInterrupts();
  uint32_t writePos = (dma->CDAR - (uint32_t)ring) / 2 % RING;
  uint32_t now = DWT->CYCCNT;
  interrupts();
  __DMB();
  cycles += now - lastCycle;
  lastCycle = now;

  uint32_t waiting = (writePos + RING - readPos) % RING;
  waiting -= waiting % CHANNELS;

  // The clock says how many samples there should be. More than a frame or two missing means
  // that the DMA went round the ring unseen, because loop() came back too late. More than half a ring
  // waiting is too late as well: the DMA could overwrite the batch before process() is done with it.
  int64_t missing = (int64_t)(cycles / CYCLES_PER_SAMPLE) - (int64_t)(taken + dropped + waiting);
  if (missing > 4 * CHANNELS || waiting > RING / 2) {
    dropped += waiting + (missing > 0 ? missing : 0);
  } else {
    uint32_t first = min(waiting, RING - readPos);  // up to the end of the ring, then from its start
    process(ring + readPos, first / CHANNELS);
    process(ring, (waiting - first) / CHANNELS);
    taken += waiting;
  }
  readPos = (readPos + waiting) % RING;

  static uint64_t nextReport = CPU_HZ;
  if (cycles >= nextReport) {
    report();
    nextReport += CPU_HZ;
  }
  delay(1);
}
