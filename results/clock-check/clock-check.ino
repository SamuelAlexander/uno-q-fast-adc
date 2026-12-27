// Does the CPU's cycle counter keep counting while the CPU sleeps? Compares it with TIM5, a hardware
// timer on the same 160 MHz clock that runs in Sleep. Also prints two registers that tell how the chip was started.
#include <Arduino_RouterBridge.h>
#include <stm32u5xx.h>

void setup() {
  Serial.begin(115200);
  RCC->APB1ENR1 |= RCC_APB1ENR1_TIM5EN;
  delay(1);
  TIM5->ARR = 0xFFFFFFFF;
  TIM5->EGR = TIM_EGR_UG;
  TIM5->CR1 = TIM_CR1_CEN;
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void loop() {
  uint32_t cycles = DWT->CYCCNT, timer = TIM5->CNT;
  delay(1000);
  cycles = DWT->CYCCNT - cycles;
  timer = TIM5->CNT - timer;
  String s = "delay(1000): " + String(cycles) + " cycles, timer " + String(timer);

  // Only sleep: from the wait-for-interrupt instruction to the next interrupt, 200 times.
  uint32_t sleepCycles = 0, sleepTimer = 0;
  for (int i = 0; i < 200; i++) {
    delay(1);
    __disable_irq();
    uint32_t mask = __get_BASEPRI();
    __set_BASEPRI(0);
    cycles = DWT->CYCCNT;
    timer = TIM5->CNT;
    __WFI();
    uint32_t cyclesAfter = DWT->CYCCNT, timerAfter = TIM5->CNT;
    sleepCycles += cyclesAfter - cycles;
    sleepTimer += timerAfter - timer;
    __set_BASEPRI(mask);
    __enable_irq();
  }
  s += " | asleep: " + String(sleepCycles) + " cycles, timer " + String(sleepTimer);
  // Bit 27 of RCC_CSR: power-on or brownout reset. DBGMCU_CR is 0 after one; OpenOCD sets 0x20.
  s += " | RCC_CSR 0x" + String(RCC->CSR, HEX) + ", DBGMCU_CR 0x" + String(DBGMCU->CR, HEX);
  Serial.println(s);
}
