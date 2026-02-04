/* USER CODE BEGIN Header */
/**
  ******************************************************************************
  * @file           : main.cpp
  * @brief          : Main program body
  ******************************************************************************
  * @attention
  *
  * Copyright (c) 2025 STMicroelectronics.
  * All rights reserved.
  *
  * This software is licensed under terms that can be found in the LICENSE file
  * in the root directory of this software component.
  * If no LICENSE file comes with this software, it is provided AS-IS.
  *
  ******************************************************************************
  */
/* USER CODE END Header */
/* Includes ------------------------------------------------------------------*/
#include "main.h"
#include "string.h"

/* Private includes ----------------------------------------------------------*/
/* USER CODE BEGIN Includes */
#include <stdio.h>
#include <stdlib.h>
#include <stdbool.h>
#include "ai_platform.h"
#include <sys/stat.h>
//#include "X_CUBE_AI.h"
#include "mfcc.h"
#include "kws.h"
#include "recorder.h"
#include "network.h"
#include "network_data.h"
/* X-Cube-AI headers must be wrapped */
extern "C" {
    #include "network.h"
    #include "network_data.h"
}
#include <stdarg.h>
#include "lcd.h"





/* USER CODE END Includes */

/* Private typedef -----------------------------------------------------------*/
/* USER CODE BEGIN PTD */

/* USER CODE END PTD */

/* Private define ------------------------------------------------------------*/
/* USER CODE BEGIN PD */

/* USER CODE END PD */

/* Private macro -------------------------------------------------------------*/
/* USER CODE BEGIN PM */

/* USER CODE END PM */

/* Private variables ---------------------------------------------------------*/

ETH_TxPacketConfig TxConfig;
ETH_DMADescTypeDef  DMARxDscrTab[ETH_RX_DESC_CNT]; /* Ethernet Rx DMA Descriptors */
ETH_DMADescTypeDef  DMATxDscrTab[ETH_TX_DESC_CNT]; /* Ethernet Tx DMA Descriptors */

ADC_HandleTypeDef hadc1;

ETH_HandleTypeDef heth;

I2C_HandleTypeDef hi2c1;

I2S_HandleTypeDef hi2s2;
DMA_HandleTypeDef hdma_spi2_rx;

TIM_HandleTypeDef htim4;

UART_HandleTypeDef huart3;

PCD_HandleTypeDef hpcd_USB_OTG_FS;

/* USER CODE BEGIN PV */

LCD_HandleTypeDef lcd;

#define SAMPLE_RATE        16000
#define RECORD_THRESHOLD   10000
#define I2S_BUF_SIZE       1000

#define MFCC_IN_SIZE 800    // Size of input window for each MFCC frame
#define MFCC_STEP_SIZE 320   // Step size between frames
#define MFCC_OUT_SIZE 10      // Number of MFCC coefficients per frame


volatile uint8_t recordingActive = 0;
volatile uint32_t recordStartTick = 0;
volatile uint32_t sampleIndex = 0;

uint16_t i2s_dma_buffer[I2S_BUF_SIZE*2];  // DMA buffer for I2S data

uint16_t LED_PINS[]  = {
    L1_Pin, L2_Pin, L3_Pin, L4_Pin, L5_Pin,
    L6_Pin, L7_Pin, L8_Pin, L9_Pin, L10_Pin
};

GPIO_TypeDef* LED_PORTS[]  = {
    L1_GPIO_Port, L2_GPIO_Port, L3_GPIO_Port, L4_GPIO_Port, L5_GPIO_Port,
    L6_GPIO_Port, L7_GPIO_Port, L8_GPIO_Port, L9_GPIO_Port, L10_GPIO_Port
};
#define NUM_LEDS (sizeof(LED_PINS)/sizeof(LED_PINS[0]))

//uint32_t pcm_index = 0;
//int32_t pcm_buffer[SAMPLE_RATE];

volatile int32_t MEOW = 0;
volatile int32_t test= 0;

uint32_t finalSampleIndex = 0;
uint32_t record_start_tick = 0;
int32_t finalAudioBuffer[SAMPLE_RATE];

uint32_t lastToggleTick = 0; // tracks last toggle time
uint8_t outletMode = 0;      // 0 = OFF, 1 = ON

#define DELAY_TOGGLE 2000   // 2 seconds delay between toggles
#define THRESHOLD 3000000   // audio volume threshold to toggle outlet

static float mfccInputFrame[MFCC_IN_SIZE];   // audio input frame
static q7_t mfccOutTmp[MFCC_OUT_SIZE];       // MFCC output (quantized)
float mfccOut[MFCC_OUT_SIZE];         // optional float version
#define MAX_FRAMES 100

ai_float mMFCC[MAX_FRAMES][MFCC_OUT_SIZE];

MFCC* mfcc = nullptr;
KWS* kws = nullptr;
Recorder* rec = nullptr;


/* ===== Audio ===== */
#define AUDIO_SAMPLES 16000
float audio_buffer[AUDIO_SAMPLES];

/* ===== MFCC ===== */
#define MFCC_COEFFS 13
#define MFCC_FRAMES 40
#define NN_INPUT_SIZE (MFCC_COEFFS * MFCC_FRAMES)

float mfcc_input[NN_INPUT_SIZE];

/* ===== X-Cube-AI ===== */
static ai_handle network = AI_HANDLE_NULL;

AI_ALIGNED(4)
static ai_u8 activations[AI_NETWORK_DATA_ACTIVATIONS_SIZE];

static ai_buffer* ai_input  = AI_NETWORK_IN;
static ai_buffer* ai_output = AI_NETWORK_OUT;



float nn_output[AI_NETWORK_OUT_1_SIZE];
float nn_input[NN_INPUT_SIZE];

#define PRE_TRIGGER_SAMPLES 4000
int32_t preTriggerBuffer[PRE_TRIGGER_SAMPLES];
uint32_t preTriggerIndex = 0;

uint8_t uart_rx;
char uart_cmd[10];
uint8_t uart_idx = 0;

#define NN_CONFIDENCE_THRESHOLD 0.6f

volatile uint8_t recordingDone = 0;


volatile uint8_t printStartMsg = 0;
volatile uint8_t printEndMsg = 0;
volatile uint32_t lastDuration = 0;
#define VOICE_LOCK_MS 2000
uint32_t lastVoiceCommand = 0;
uint8_t lastCommand = 255; // 0=OFF, 1=ON, 255=none


// ===== Adaptive threshold =====
float noiseEstimate = 0.0f;             // current noise level estimate
float adaptiveThreshold = 9000.0f;      // initial threshold
float lastPrintedThreshold = -1.0f;     // for printing only on change

#define MIN_THRESHOLD 9000               // minimum threshold
#define MAX_THRESHOLD 20000              // maximum threshold
#define THRESHOLD_FACTOR 2.0f           // multiplier of noise to trigger
#define THRESH_PRINT_DELTA 500.0f       // print when threshold changes more than this

// Ambient measurement timing
uint32_t lastAmbientTick = 0;            // last time noise was measured
#define AMBIENT_INTERVAL_MS 5000         // measure ambient every 5 seconds

volatile uint8_t lcdUpdateFlag = 0;
char lcdLine1[17];
char lcdLine2[17];

// For one-time messages
volatile uint8_t thresholdMessageShown = 0; // 0 = none, 1 = optimal shown, 2 = quiet shown
volatile uint8_t thresholdMessage = 0;
volatile uint8_t Stop1= 0;
volatile uint8_t Stop2= 0;


// ===== Potentiometer =====
uint32_t potValue = 0;          // raw ADC value (0–4095)
uint32_t onDurationMs = 3000;   // default ON time

#define MIN_ON_TIME_MS 5000     // 5 second
#define MAX_ON_TIME_MS 15000    // 15 seconds

// ===== Auto-OFF timer =====
uint32_t socketOnStart = 0;
uint8_t autoOffActive = 0;
uint32_t lastOnDurationMs = 0;








/* USER CODE END PV */

/* Private function prototypes -----------------------------------------------*/
void SystemClock_Config(void);
static void MX_GPIO_Init(void);
static void MX_DMA_Init(void);
static void MX_ETH_Init(void);
static void MX_USART3_UART_Init(void);
static void MX_USB_OTG_FS_PCD_Init(void);
static void MX_TIM4_Init(void);
static void MX_I2S2_Init(void);
static void MX_I2C1_Init(void);
static void MX_ADC1_Init(void);
/* USER CODE BEGIN PFP */
// Main function with C linkage


/* USER CODE END PFP */

/* Private user code ---------------------------------------------------------*/
/* USER CODE BEGIN 0 */

void uart_print(const char *msg)
{
    HAL_UART_Transmit(&huart3, (uint8_t *)msg, strlen(msg), HAL_MAX_DELAY);
}
void lcd_print_message(const char* line1, const char* line2)
{
    LCD_Clear(&lcd);
    LCD_SetCursor(&lcd, 0, 0);
    LCD_Print(&lcd, line1);

    if (line2 != NULL)
    {
        LCD_SetCursor(&lcd, 1, 0);
        LCD_Print(&lcd, line2);
    }
}

uint32_t ReadPotentiometer(void)
{
    HAL_ADC_Start(&hadc1);
    HAL_ADC_PollForConversion(&hadc1, HAL_MAX_DELAY);
    uint32_t value = HAL_ADC_GetValue(&hadc1);
    HAL_ADC_Stop(&hadc1);

    return value;
}
uint32_t PotToTimeMs(uint32_t pot)
{
    return MIN_ON_TIME_MS +
           (pot * (MAX_ON_TIME_MS - MIN_ON_TIME_MS)) / 4095;
}





void delay350Microseconds(uint32_t del_350_micro) { // max 65535, sufficient for transmission //Aufgabe 1.3
  __HAL_TIM_SET_COUNTER(&htim4 ,0);
  while(__HAL_TIM_GET_COUNTER(&htim4) < del_350_micro*350); // blocking wait

}


void transmit(int nHighPulses, int nLowPulses) {//Aufgabe 1.3, siehe Hinweis
  //digitalWrite(RCLpin, HIGH);   //ORIGINAL
  HAL_GPIO_WritePin(send_GPIO_Port, send_Pin, GPIO_PIN_RESET);;      // invertiert da externer PullDown Transistor am Sender als 3V3 Pegelwandler
  delay350Microseconds(nHighPulses);
  //delayMicroseconds( 350 * nHighPulses); (Arduino impelmentation, Timer is set such that its already a multiple of 350 us)
  //digitalWrite(RCLpin, LOW);  //ORIGINAL
  HAL_GPIO_WritePin(send_GPIO_Port, send_Pin, GPIO_PIN_SET);  // invertiert da externer PullDown Transistor am Sender als 3V3 Pegelwandler
  delay350Microseconds(nLowPulses);
  //delayMicroseconds( 350 * nLowPulses); (Arduino impelmentation, Timer is set such that its already a multiple of 350 us)
}


void sendSequence(uint16_t code) {//Aufgabe 2.2, siehe Hinweis

  for (int nRepeat=0; nRepeat<10; nRepeat++) {
    for (int i=0; i<12; i++) {
    	transmit(1,3);
      if ((code << i) & (1 << 11)) {
    	  transmit(1,3);
      } else {
    	  transmit(3,1);
      }
    }
    transmit(1,31);
  }
}


void setLEDs(uint8_t count)
{
    for (size_t i = 0; i < NUM_LEDS; i++)
    {
        HAL_GPIO_WritePin(LED_PORTS[i], LED_PINS[i], (i < count) ? GPIO_PIN_SET : GPIO_PIN_RESET);
    }
}


// Map a single PCM sample to LED count (0-10)
uint8_t getLEDLevel(int32_t sample)
{
    sample = abs(sample);
    // Max 24-bit signed sample = 8388607
    uint8_t level = (sample * 10) / 20000;  // scale 0 to 10
    if(level > 10) level = 10;
    return level;
}


void processSample(uint16_t high, uint16_t low)
{
	test=0;
    // Combine two 16-bit words into 24-bit sample
    int32_t sample = ((int32_t)high << 16) | low;  // still gives 32-bit signed
    sample >>= 14; // Shift down to get correct 24-bit range

    /*if(pcm_index < SAMPLE_RATE)
            pcm_buffer[pcm_index++] = sample;*/

    test=sample;

    // --- Store sample in pre-trigger ring buffer ---
    preTriggerBuffer[preTriggerIndex] = sample;
    preTriggerIndex = (preTriggerIndex + 1) % PRE_TRIGGER_SAMPLES;

    // Absolute amplitude
    float absSample = (float)abs(sample);

    // --- Update ambient noise every AMBIENT_INTERVAL_MS ---
    uint32_t now = HAL_GetTick();
    static float avgNoise = 0.0f;
    static uint32_t ambientCount = 0;
    static float ambientSum = 0.0f;

    ambientSum += absSample;
    ambientCount++;

    if (now - lastAmbientTick >= AMBIENT_INTERVAL_MS)
    {
        if(ambientCount > 0)
        {
            avgNoise = ambientSum / ambientCount;

            float targetThreshold = avgNoise * THRESHOLD_FACTOR;

            // Clamp to min/max
            if(targetThreshold < MIN_THRESHOLD) targetThreshold = MIN_THRESHOLD;
            if(targetThreshold > MAX_THRESHOLD) targetThreshold = MAX_THRESHOLD;

            // Smoothly update adaptiveThreshold
            if(targetThreshold > adaptiveThreshold)
                adaptiveThreshold = 0.9f * adaptiveThreshold + 0.1f * targetThreshold; // slow rise
            else
                adaptiveThreshold = 0.7f * adaptiveThreshold + 0.3f * targetThreshold; // faster fall

            // Print if changed enough
            if(fabsf(adaptiveThreshold - lastPrintedThreshold) > THRESH_PRINT_DELTA)
            {
                char buf[64];
                int len = snprintf(buf, sizeof(buf),"Adaptive Threshold: %.0f\r\n",adaptiveThreshold);
                HAL_UART_Transmit(&huart3, (uint8_t*)buf, len, HAL_MAX_DELAY);

                lastPrintedThreshold = adaptiveThreshold;

                // Reset message flag so new messages can appear
                if ((adaptiveThreshold > 10000 && adaptiveThreshold < 12000) && Stop1 == 0)
                	thresholdMessage=1;
                if(adaptiveThreshold > 12000 && Stop2 == 0)
                    thresholdMessageShown = 1;



            }
        }

        // Reset for next measurement
        ambientSum = 0.0f;
        ambientCount = 0;
        lastAmbientTick = now;
    }



    // Map to LED
    uint8_t level = getLEDLevel(sample);
    setLEDs(level);


    // --- Check for threshold ---
	if(!recordingActive && absSample >= adaptiveThreshold)
	{
		recordingActive = 1;
		finalSampleIndex = 0;
		record_start_tick = HAL_GetTick();

		// --- Copy pre-trigger samples into final buffer ---
		for (uint32_t i = 0; i < PRE_TRIGGER_SAMPLES; i++)
		{
			uint32_t idx = (preTriggerIndex + i) % PRE_TRIGGER_SAMPLES;
			finalAudioBuffer[finalSampleIndex++] = preTriggerBuffer[idx];
		}
		printStartMsg = 1;
	}

	// --- Store sample if recording active ---
	if(recordingActive)
	{
		if (finalSampleIndex < SAMPLE_RATE)
		{
			finalAudioBuffer[finalSampleIndex++] = sample;

		}
		else
		{
		    recordingActive = 0;
		    lastDuration = HAL_GetTick() - record_start_tick;
		    recordingDone = 1;
		    printEndMsg = 1;     // FLAG ONLY

		}


	}


}

void RunMFCCAndNN()
{
	HAL_UART_Transmit(&huart3,
	    (uint8_t*)"Feature extraction started\r\n",
	    strlen("Feature extraction started\r\n"),
	    HAL_MAX_DELAY);

	// Feature extraction

	int feature_counter = 0;
	for (int i = 0; i < 16000-MFCC_STEP_SIZE; i+=MFCC_STEP_SIZE,feature_counter++) {
		for (int j = 0; j < MFCC_IN_SIZE; j++) {
			if (i+j >= 16000)
				mfccInputFrame[j] = 0;
			else {
				mfccInputFrame[j] = (float) rec->get(i+j);
				//printf("%f, ", mfccInputFrame[j]);
			}

		}
		mfcc->mfcc_compute(mfccInputFrame, mfccOutTmp);
		for (int k = 0; k < MFCC_OUT_SIZE; k++) {
			kws->mMFCC[feature_counter][k] = (ai_float) mfccOutTmp[k];
		}
	}
	uart_print("Feature extraction ended\r\n");
//-------------------------------------------------------------------------------------
	float energy = 0.0f;
	for (int f = 0; f < MFCC_FRAMES; f++)
	{
	    for (int c = 0; c < MFCC_COEFFS; c++)
	    {
	        energy += fabsf(kws->mMFCC[f][c]);
	    }
	}

	if (energy < 30.0f)
	{
	    uart_print("Silence detected, skipping NN\r\n");
	    return;
	}

//---------------------------------------------------------------------------
    int index = kws->runInference(1);
    std::string word = kws->indexToWord(index);

    uart_print("Recognized: ");
    uart_print(word.c_str());
    uart_print("\r\n");

    if (word == "ON" && outletMode == 0)
    {
        sendSequence(0b111111000010);
        outletMode = 1;
        if (onDurationMs / 1000 >= 5 && onDurationMs / 1000 < 6)
        {
            lcd_print_message("Socket ON", "Unlimited ;)");
        }

        else {
            char buf[16];
            snprintf(buf, sizeof(buf), "ON for %lus", onDurationMs / 1000);
            lcd_print_message("Socket ON", buf);
        }


        uart_print("Socket ON (voice)\r\n");
        // Only use auto-off timer if potentiometer is above MIN_ON_TIME_MS
        if (onDurationMs > 6000)
        {
            socketOnStart = HAL_GetTick();
            autoOffActive = 1;  // timer active
        }
        else
        {
            autoOffActive = 0;  // manual ON, stay ON until OFF command
        }

    }
    else if (word == "OFF" && outletMode == 1)
    {
        sendSequence(0b111111000001);
        outletMode = 0;
        autoOffActive = 0;
        lcd_print_message("Socket OFF", "(voice) :(");
        uart_print("Socket OFF (voice)\r\n");

    }



}





extern "C" void HAL_I2S_RxHalfCpltCallback(I2S_HandleTypeDef *hi2s)
{
    for(int i=0; i<I2S_BUF_SIZE*2; i+=4)
    {
    	processSample(i2s_dma_buffer[i], i2s_dma_buffer[i+1]);
        if (std::abs(test)>MEOW)
        	MEOW=std::abs(test);

    }

}

extern "C" void HAL_I2S_RxCpltCallback(I2S_HandleTypeDef *hi2s)
{

    for(int i=I2S_BUF_SIZE; i<I2S_BUF_SIZE*2; i+=4)
    {
    	processSample(i2s_dma_buffer[i], i2s_dma_buffer[i+1]);
    	if (std::abs(test)>MEOW)
				MEOW=std::abs(test);
    }

}





void AI_Init()
{
    ai_error err;

    err = ai_network_create(&network, AI_NETWORK_DATA_CONFIG);
    if (err.type != AI_ERROR_NONE)
    {
        //printf("AI create error: %d %d\r\n", err.type, err.code);
        return;
    }

    const ai_network_params params = {
        AI_NETWORK_DATA_WEIGHTS(ai_network_data_weights_get()),
        AI_NETWORK_DATA_ACTIVATIONS(activations)
    };

    if (!ai_network_init(network, &params))
    {
        err = ai_network_get_error(network);
        //printf("AI init error: %d %d\r\n", err.type, err.code);
        return;
    }

    uart_print("AI initialized\r\n");

}

/* USER CODE END 0 */

/**
  * @brief  The application entry point.
  * @retval int
  */
int main(void)
{

  /* USER CODE BEGIN 1 */

  /* USER CODE END 1 */

  /* MCU Configuration--------------------------------------------------------*/

  /* Reset of all peripherals, Initializes the Flash interface and the Systick. */
  HAL_Init();

  /* USER CODE BEGIN Init */
  lcd.i2c = &hi2c1;
  lcd.i2c_addr = 0x3f<< 1;   // use the macro
  lcd.backlight_enable = 1;

  /* USER CODE END Init */

  /* Configure the system clock */
  SystemClock_Config();

  /* USER CODE BEGIN SysInit */

  /* USER CODE END SysInit */

  /* Initialize all configured peripherals */
  MX_GPIO_Init();
  MX_DMA_Init();
  MX_ETH_Init();
  MX_USART3_UART_Init();
  MX_USB_OTG_FS_PCD_Init();
  MX_TIM4_Init();
  MX_I2S2_Init();
  MX_I2C1_Init();
  MX_ADC1_Init();
  /* USER CODE BEGIN 2 */
  HAL_TIM_Base_Start(&htim4);



  uart_print("=== System Starting ===\r\n");
  uart_print("Initializing I2S...\r\n");
  HAL_I2S_Receive_DMA(&hi2s2, i2s_dma_buffer, I2S_BUF_SIZE);
  uart_print("I2S Started\r\n");

  uart_print("Creating MFCC objects...\r\n");
  mfcc = new MFCC(MFCC_OUT_SIZE, MFCC_IN_SIZE, 2);
  uart_print("MFCC created\r\n");

  kws = new KWS();
  uart_print("KWS created\r\n");

  rec = new Recorder(finalAudioBuffer, SAMPLE_RATE);
  uart_print("Recorder created\r\n");
  uart_print("MFCC objects created\r\n");

  uart_print("Initializing AI...\r\n");
  AI_Init();
  uart_print("=== System Ready ===\r\n");
  uart_print("Waiting for audio input...\r\n");

  /* ===== LCD INIT FIRST ===== */

  HAL_Delay(50);
  LCD_Begin(&lcd);
  HAL_Delay(50);
  LCD_Clear(&lcd);


  LCD_SetCursor(&lcd, 0, 0);
  LCD_Print(&lcd, "System Ready");

  /* USER CODE END 2 */

  /* Infinite loop */
  /* USER CODE BEGIN WHILE */
  while (1)
  {

    /* USER CODE END WHILE */

    /* USER CODE BEGIN 3 */
    potValue = ReadPotentiometer();
    onDurationMs = PotToTimeMs(potValue);


	if (printStartMsg)
	{
	  printStartMsg = 0;
	  HAL_UART_Transmit(&huart3,
		  (uint8_t*)"Aufnahme beginnt\r\n",
		  18, HAL_MAX_DELAY);
	}

	if (printEndMsg)
	{
	  printEndMsg = 0;
	  char buf[64];
	  int len = snprintf(buf, sizeof(buf),
		  "Recording ended. Duration: %lu ms\r\n",
		  lastDuration);
	  HAL_UART_Transmit(&huart3,
		  (uint8_t*)buf, len, HAL_MAX_DELAY);
	}

	if (recordingDone)
	{
		recordingDone = 0;
		// STOP AUDIO INTERRUPTS
		HAL_I2S_DMAStop(&hi2s2);

		RunMFCCAndNN();

		// RESTART AUDIO AFTER MFCC
		HAL_I2S_Receive_DMA(&hi2s2, i2s_dma_buffer, I2S_BUF_SIZE);
	}

	// Show special messages once

    if (adaptiveThreshold>12000 && Stop1 == 1)
    	Stop1= 0;
    else if (adaptiveThreshold > 10000 && adaptiveThreshold < 12000 && Stop2 == 1)
    	Stop2= 0;
    else if (thresholdMessage)
	{
		lcd_print_message("Optimal to speak", "Speak :)");
		HAL_Delay(3000);
		HAL_UART_Transmit(&huart3,(uint8_t*)"Optimal to speak\r\n",18, HAL_MAX_DELAY);
		Stop1= 1;// only print once
		thresholdMessage=0;
	}

	else if (thresholdMessageShown)
	{
		lcd_print_message("Go to quieter", "place :(");
		HAL_Delay(3000);
		HAL_UART_Transmit(&huart3,(uint8_t*)"quieterrrrrrrrrrrrr\r\n",18, HAL_MAX_DELAY);
		Stop2 = 1; // only print once
		thresholdMessageShown=0;
	}

    potValue = ReadPotentiometer();
    onDurationMs = PotToTimeMs(potValue);
    //static uint32_t lastPotPrint = 0;

    if (abs((int32_t)onDurationMs - (int32_t)lastOnDurationMs) >= 500)
    {
    	lastOnDurationMs = onDurationMs;
    	if (onDurationMs / 1000 == 5){
            lcd_print_message("ON Time ", "unlimited :)");
    	}
    	else{
            char buf[20];
            snprintf(buf, sizeof(buf), "ON time: %lus", onDurationMs / 1000);
            lcd_print_message(buf, "Say ON");
            HAL_UART_Transmit(&huart3,(uint8_t*)"shittttttttttttt\r\n",18, HAL_MAX_DELAY);
    	}

    }

    if (autoOffActive && outletMode == 1)
    {
        if (HAL_GetTick() - socketOnStart >= onDurationMs)
        {
        	HAL_I2S_DMAStop(&hi2s2);
            sendSequence(0b111111000001);   // OFF
            HAL_I2S_Receive_DMA(&hi2s2, i2s_dma_buffer, I2S_BUF_SIZE);
            outletMode = 0;
            autoOffActive = 0;

            lcd_print_message("Socket OFF", "Timer done");
            uart_print("Socket OFF (auto)\r\n");
        }
    }




  }
  /* USER CODE END 3 */
}

/**
  * @brief System Clock Configuration
  * @retval None
  */
void SystemClock_Config(void)
{
  RCC_OscInitTypeDef RCC_OscInitStruct = {0};
  RCC_ClkInitTypeDef RCC_ClkInitStruct = {0};

  /** Configure the main internal regulator output voltage
  */
  __HAL_RCC_PWR_CLK_ENABLE();
  __HAL_PWR_VOLTAGESCALING_CONFIG(PWR_REGULATOR_VOLTAGE_SCALE1);

  /** Initializes the RCC Oscillators according to the specified parameters
  * in the RCC_OscInitTypeDef structure.
  */
  RCC_OscInitStruct.OscillatorType = RCC_OSCILLATORTYPE_HSE;
  RCC_OscInitStruct.HSEState = RCC_HSE_BYPASS;
  RCC_OscInitStruct.PLL.PLLState = RCC_PLL_ON;
  RCC_OscInitStruct.PLL.PLLSource = RCC_PLLSOURCE_HSE;
  RCC_OscInitStruct.PLL.PLLM = 4;
  RCC_OscInitStruct.PLL.PLLN = 168;
  RCC_OscInitStruct.PLL.PLLP = RCC_PLLP_DIV2;
  RCC_OscInitStruct.PLL.PLLQ = 7;
  if (HAL_RCC_OscConfig(&RCC_OscInitStruct) != HAL_OK)
  {
    Error_Handler();
  }

  /** Initializes the CPU, AHB and APB buses clocks
  */
  RCC_ClkInitStruct.ClockType = RCC_CLOCKTYPE_HCLK|RCC_CLOCKTYPE_SYSCLK
                              |RCC_CLOCKTYPE_PCLK1|RCC_CLOCKTYPE_PCLK2;
  RCC_ClkInitStruct.SYSCLKSource = RCC_SYSCLKSOURCE_PLLCLK;
  RCC_ClkInitStruct.AHBCLKDivider = RCC_SYSCLK_DIV1;
  RCC_ClkInitStruct.APB1CLKDivider = RCC_HCLK_DIV4;
  RCC_ClkInitStruct.APB2CLKDivider = RCC_HCLK_DIV2;

  if (HAL_RCC_ClockConfig(&RCC_ClkInitStruct, FLASH_LATENCY_5) != HAL_OK)
  {
    Error_Handler();
  }
}

/**
  * @brief ADC1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_ADC1_Init(void)
{

  /* USER CODE BEGIN ADC1_Init 0 */

  /* USER CODE END ADC1_Init 0 */

  ADC_ChannelConfTypeDef sConfig = {0};

  /* USER CODE BEGIN ADC1_Init 1 */

  /* USER CODE END ADC1_Init 1 */

  /** Configure the global features of the ADC (Clock, Resolution, Data Alignment and number of conversion)
  */
  hadc1.Instance = ADC1;
  hadc1.Init.ClockPrescaler = ADC_CLOCK_SYNC_PCLK_DIV4;
  hadc1.Init.Resolution = ADC_RESOLUTION_12B;
  hadc1.Init.ScanConvMode = DISABLE;
  hadc1.Init.ContinuousConvMode = DISABLE;
  hadc1.Init.DiscontinuousConvMode = DISABLE;
  hadc1.Init.ExternalTrigConvEdge = ADC_EXTERNALTRIGCONVEDGE_NONE;
  hadc1.Init.ExternalTrigConv = ADC_SOFTWARE_START;
  hadc1.Init.DataAlign = ADC_DATAALIGN_RIGHT;
  hadc1.Init.NbrOfConversion = 1;
  hadc1.Init.DMAContinuousRequests = DISABLE;
  hadc1.Init.EOCSelection = ADC_EOC_SINGLE_CONV;
  if (HAL_ADC_Init(&hadc1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure for the selected ADC regular channel its corresponding rank in the sequencer and its sample time.
  */
  sConfig.Channel = ADC_CHANNEL_0;
  sConfig.Rank = 1;
  sConfig.SamplingTime = ADC_SAMPLETIME_3CYCLES;
  if (HAL_ADC_ConfigChannel(&hadc1, &sConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN ADC1_Init 2 */

  /* USER CODE END ADC1_Init 2 */

}

/**
  * @brief ETH Initialization Function
  * @param None
  * @retval None
  */
static void MX_ETH_Init(void)
{

  /* USER CODE BEGIN ETH_Init 0 */

  /* USER CODE END ETH_Init 0 */

   static uint8_t MACAddr[6];

  /* USER CODE BEGIN ETH_Init 1 */

  /* USER CODE END ETH_Init 1 */
  heth.Instance = ETH;
  MACAddr[0] = 0x00;
  MACAddr[1] = 0x80;
  MACAddr[2] = 0xE1;
  MACAddr[3] = 0x00;
  MACAddr[4] = 0x00;
  MACAddr[5] = 0x00;
  heth.Init.MACAddr = &MACAddr[0];
  heth.Init.MediaInterface = HAL_ETH_RMII_MODE;
  heth.Init.TxDesc = DMATxDscrTab;
  heth.Init.RxDesc = DMARxDscrTab;
  heth.Init.RxBuffLen = 1524;

  /* USER CODE BEGIN MACADDRESS */

  /* USER CODE END MACADDRESS */

  if (HAL_ETH_Init(&heth) != HAL_OK)
  {
    Error_Handler();
  }

  memset(&TxConfig, 0 , sizeof(ETH_TxPacketConfig));
  TxConfig.Attributes = ETH_TX_PACKETS_FEATURES_CSUM | ETH_TX_PACKETS_FEATURES_CRCPAD;
  TxConfig.ChecksumCtrl = ETH_CHECKSUM_IPHDR_PAYLOAD_INSERT_PHDR_CALC;
  TxConfig.CRCPadCtrl = ETH_CRC_PAD_INSERT;
  /* USER CODE BEGIN ETH_Init 2 */

  /* USER CODE END ETH_Init 2 */

}

/**
  * @brief I2C1 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2C1_Init(void)
{

  /* USER CODE BEGIN I2C1_Init 0 */

  /* USER CODE END I2C1_Init 0 */

  /* USER CODE BEGIN I2C1_Init 1 */

  /* USER CODE END I2C1_Init 1 */
  hi2c1.Instance = I2C1;
  hi2c1.Init.ClockSpeed = 100000;
  hi2c1.Init.DutyCycle = I2C_DUTYCYCLE_2;
  hi2c1.Init.OwnAddress1 = 0;
  hi2c1.Init.AddressingMode = I2C_ADDRESSINGMODE_7BIT;
  hi2c1.Init.DualAddressMode = I2C_DUALADDRESS_DISABLE;
  hi2c1.Init.OwnAddress2 = 0;
  hi2c1.Init.GeneralCallMode = I2C_GENERALCALL_DISABLE;
  hi2c1.Init.NoStretchMode = I2C_NOSTRETCH_DISABLE;
  if (HAL_I2C_Init(&hi2c1) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Analogue filter
  */
  if (HAL_I2CEx_ConfigAnalogFilter(&hi2c1, I2C_ANALOGFILTER_ENABLE) != HAL_OK)
  {
    Error_Handler();
  }

  /** Configure Digital filter
  */
  if (HAL_I2CEx_ConfigDigitalFilter(&hi2c1, 0) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2C1_Init 2 */

  /* USER CODE END I2C1_Init 2 */

}

/**
  * @brief I2S2 Initialization Function
  * @param None
  * @retval None
  */
static void MX_I2S2_Init(void)
{

  /* USER CODE BEGIN I2S2_Init 0 */

  /* USER CODE END I2S2_Init 0 */

  /* USER CODE BEGIN I2S2_Init 1 */

  /* USER CODE END I2S2_Init 1 */
  hi2s2.Instance = SPI2;
  hi2s2.Init.Mode = I2S_MODE_MASTER_RX;
  hi2s2.Init.Standard = I2S_STANDARD_PHILIPS;
  hi2s2.Init.DataFormat = I2S_DATAFORMAT_24B;
  hi2s2.Init.MCLKOutput = I2S_MCLKOUTPUT_DISABLE;
  hi2s2.Init.AudioFreq = I2S_AUDIOFREQ_16K;
  hi2s2.Init.CPOL = I2S_CPOL_LOW;
  hi2s2.Init.ClockSource = I2S_CLOCK_PLL;
  hi2s2.Init.FullDuplexMode = I2S_FULLDUPLEXMODE_DISABLE;
  if (HAL_I2S_Init(&hi2s2) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN I2S2_Init 2 */

  /* USER CODE END I2S2_Init 2 */

}

/**
  * @brief TIM4 Initialization Function
  * @param None
  * @retval None
  */
static void MX_TIM4_Init(void)
{

  /* USER CODE BEGIN TIM4_Init 0 */

  /* USER CODE END TIM4_Init 0 */

  TIM_ClockConfigTypeDef sClockSourceConfig = {0};
  TIM_MasterConfigTypeDef sMasterConfig = {0};

  /* USER CODE BEGIN TIM4_Init 1 */

  /* USER CODE END TIM4_Init 1 */
  htim4.Instance = TIM4;
  htim4.Init.Prescaler = 83;
  htim4.Init.CounterMode = TIM_COUNTERMODE_UP;
  htim4.Init.Period = 65535;
  htim4.Init.ClockDivision = TIM_CLOCKDIVISION_DIV1;
  htim4.Init.AutoReloadPreload = TIM_AUTORELOAD_PRELOAD_DISABLE;
  if (HAL_TIM_Base_Init(&htim4) != HAL_OK)
  {
    Error_Handler();
  }
  sClockSourceConfig.ClockSource = TIM_CLOCKSOURCE_INTERNAL;
  if (HAL_TIM_ConfigClockSource(&htim4, &sClockSourceConfig) != HAL_OK)
  {
    Error_Handler();
  }
  sMasterConfig.MasterOutputTrigger = TIM_TRGO_RESET;
  sMasterConfig.MasterSlaveMode = TIM_MASTERSLAVEMODE_DISABLE;
  if (HAL_TIMEx_MasterConfigSynchronization(&htim4, &sMasterConfig) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN TIM4_Init 2 */

  /* USER CODE END TIM4_Init 2 */

}

/**
  * @brief USART3 Initialization Function
  * @param None
  * @retval None
  */
static void MX_USART3_UART_Init(void)
{

  /* USER CODE BEGIN USART3_Init 0 */

  /* USER CODE END USART3_Init 0 */

  /* USER CODE BEGIN USART3_Init 1 */

  /* USER CODE END USART3_Init 1 */
  huart3.Instance = USART3;
  huart3.Init.BaudRate = 115200;
  huart3.Init.WordLength = UART_WORDLENGTH_8B;
  huart3.Init.StopBits = UART_STOPBITS_1;
  huart3.Init.Parity = UART_PARITY_NONE;
  huart3.Init.Mode = UART_MODE_TX_RX;
  huart3.Init.HwFlowCtl = UART_HWCONTROL_NONE;
  huart3.Init.OverSampling = UART_OVERSAMPLING_16;
  if (HAL_UART_Init(&huart3) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USART3_Init 2 */

  /* USER CODE END USART3_Init 2 */

}

/**
  * @brief USB_OTG_FS Initialization Function
  * @param None
  * @retval None
  */
static void MX_USB_OTG_FS_PCD_Init(void)
{

  /* USER CODE BEGIN USB_OTG_FS_Init 0 */

  /* USER CODE END USB_OTG_FS_Init 0 */

  /* USER CODE BEGIN USB_OTG_FS_Init 1 */

  /* USER CODE END USB_OTG_FS_Init 1 */
  hpcd_USB_OTG_FS.Instance = USB_OTG_FS;
  hpcd_USB_OTG_FS.Init.dev_endpoints = 4;
  hpcd_USB_OTG_FS.Init.speed = PCD_SPEED_FULL;
  hpcd_USB_OTG_FS.Init.dma_enable = DISABLE;
  hpcd_USB_OTG_FS.Init.phy_itface = PCD_PHY_EMBEDDED;
  hpcd_USB_OTG_FS.Init.Sof_enable = ENABLE;
  hpcd_USB_OTG_FS.Init.low_power_enable = DISABLE;
  hpcd_USB_OTG_FS.Init.lpm_enable = DISABLE;
  hpcd_USB_OTG_FS.Init.vbus_sensing_enable = ENABLE;
  hpcd_USB_OTG_FS.Init.use_dedicated_ep1 = DISABLE;
  if (HAL_PCD_Init(&hpcd_USB_OTG_FS) != HAL_OK)
  {
    Error_Handler();
  }
  /* USER CODE BEGIN USB_OTG_FS_Init 2 */

  /* USER CODE END USB_OTG_FS_Init 2 */

}

/**
  * Enable DMA controller clock
  */
static void MX_DMA_Init(void)
{

  /* DMA controller clock enable */
  __HAL_RCC_DMA1_CLK_ENABLE();

  /* DMA interrupt init */
  /* DMA1_Stream3_IRQn interrupt configuration */
  HAL_NVIC_SetPriority(DMA1_Stream3_IRQn, 0, 0);
  HAL_NVIC_EnableIRQ(DMA1_Stream3_IRQn);

}

/**
  * @brief GPIO Initialization Function
  * @param None
  * @retval None
  */
static void MX_GPIO_Init(void)
{
  GPIO_InitTypeDef GPIO_InitStruct = {0};
  /* USER CODE BEGIN MX_GPIO_Init_1 */

  /* USER CODE END MX_GPIO_Init_1 */

  /* GPIO Ports Clock Enable */
  __HAL_RCC_GPIOC_CLK_ENABLE();
  __HAL_RCC_GPIOF_CLK_ENABLE();
  __HAL_RCC_GPIOH_CLK_ENABLE();
  __HAL_RCC_GPIOA_CLK_ENABLE();
  __HAL_RCC_GPIOB_CLK_ENABLE();
  __HAL_RCC_GPIOD_CLK_ENABLE();
  __HAL_RCC_GPIOG_CLK_ENABLE();

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(send_GPIO_Port, send_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOB, LD1_Pin|LD3_Pin|L4_Pin|L5_Pin
                          |L6_Pin|L7_Pin|LD2_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(USB_PowerSwitchOn_GPIO_Port, USB_PowerSwitchOn_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin Output Level */
  HAL_GPIO_WritePin(GPIOD, L1_Pin|L2_Pin|L3_Pin|L8_Pin
                          |L9_Pin|L10_Pin, GPIO_PIN_RESET);

  /*Configure GPIO pin : USER_Btn_Pin */
  GPIO_InitStruct.Pin = USER_Btn_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_IT_RISING;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(USER_Btn_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : send_Pin */
  GPIO_InitStruct.Pin = send_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(send_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : LD1_Pin LD3_Pin L4_Pin L5_Pin
                           L6_Pin L7_Pin LD2_Pin */
  GPIO_InitStruct.Pin = LD1_Pin|LD3_Pin|L4_Pin|L5_Pin
                          |L6_Pin|L7_Pin|LD2_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOB, &GPIO_InitStruct);

  /*Configure GPIO pin : USB_PowerSwitchOn_Pin */
  GPIO_InitStruct.Pin = USB_PowerSwitchOn_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(USB_PowerSwitchOn_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pin : USB_OverCurrent_Pin */
  GPIO_InitStruct.Pin = USB_OverCurrent_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_INPUT;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  HAL_GPIO_Init(USB_OverCurrent_GPIO_Port, &GPIO_InitStruct);

  /*Configure GPIO pins : L1_Pin L2_Pin L3_Pin L8_Pin
                           L9_Pin L10_Pin */
  GPIO_InitStruct.Pin = L1_Pin|L2_Pin|L3_Pin|L8_Pin
                          |L9_Pin|L10_Pin;
  GPIO_InitStruct.Mode = GPIO_MODE_OUTPUT_PP;
  GPIO_InitStruct.Pull = GPIO_NOPULL;
  GPIO_InitStruct.Speed = GPIO_SPEED_FREQ_LOW;
  HAL_GPIO_Init(GPIOD, &GPIO_InitStruct);

  /* USER CODE BEGIN MX_GPIO_Init_2 */

  /* USER CODE END MX_GPIO_Init_2 */
}

/* USER CODE BEGIN 4 */


/* USER CODE END 4 */

/**
  * @brief  This function is executed in case of error occurrence.
  * @retval None
  */
void Error_Handler(void)
{
  /* USER CODE BEGIN Error_Handler_Debug */
  /* User can add his own implementation to report the HAL error return state */
  __disable_irq();
  while (1)
  {
  }
  /* USER CODE END Error_Handler_Debug */
}
#ifdef USE_FULL_ASSERT
/**
  * @brief  Reports the name of the source file and the source line number
  *         where the assert_param error has occurred.
  * @param  file: pointer to the source file name
  * @param  line: assert_param error line source number
  * @retval None
  */
void assert_failed(uint8_t *file, uint32_t line)
{
  /* USER CODE BEGIN 6 */
  /* User can add his own implementation to report the file name and line number,
     ex: printf("Wrong parameters value: file %s on line %d\r\n", file, line) */
  /* USER CODE END 6 */
}
#endif /* USE_FULL_ASSERT */
