
/*
  Bioreactor pH Monitoring & Pump Control

  pH Sensor: SEN0161
  Arduino: Uno / Kora328

  Acid Pump: D9
  Alkali Pump: D5

  Computer Master Switch:
    ON     = Enable automatic pump control
    OFF    = Disable both pumps
    STATUS = Show system status

  Default: Pumps DISABLED
*/

#define SensorPin A0
#define Offset -20.5030
#define LED 13
#define ArrayLenth 40

// ---------- pH settings ----------

const float defaultPH = 5.00;
const float pHTolerance = 0.20;

const float pH_Min = defaultPH - pHTolerance;
const float pH_Max = defaultPH + pHTolerance;

// ---------- Pump pins ----------

const int AcidPump = 9;
const int AlkaliPump = 5;   // moved off D10 on 7 Dec: D10 went to the stirrer MOSFET

// ---------- Timing ----------

const unsigned long samplingInterval = 3;
const unsigned long printInterval = 1000;

const unsigned long pumpRunTime = 500;
const unsigned long mixingTime = 10000;

// ---------- Sensor variables ----------

int pHArray[ArrayLenth] = {0};

int pHArrayIndex = 0;
int sampleCount = 0;

float voltage = 0;
float pHValue = 0;

unsigned long samplingTime = 0;
unsigned long printTime = 0;

// ---------- Pump variables ----------

bool pumpActive = false;

unsigned long pumpStartTime = 0;
unsigned long nextControlTime = 0;

// ---------- Computer master switch ----------

// Default OFF: pumps cannot run until ON command
bool masterSwitch = false;

String serialCommand = "";

// ---------- Setup ----------

void setup()
{
  pinMode(LED, OUTPUT);

  pinMode(AcidPump, OUTPUT);
  pinMode(AlkaliPump, OUTPUT);

  stopPumps();

  Serial.begin(9600);

  Serial.println("================================");
  Serial.println("Bioreactor pH Control System");
  Serial.println("================================");

  Serial.print("Target pH: ");
  Serial.println(defaultPH, 2);

  Serial.print("Control range: ");
  Serial.print(pH_Min, 2);
  Serial.print(" - ");
  Serial.println(pH_Max, 2);

  Serial.println("MASTER SWITCH: OFF");
  Serial.println("Commands: ON / OFF / STATUS");
  Serial.println("pH monitoring is always active.");
}

// ---------- Main loop ----------

void loop()
{
  unsigned long now = millis();

  // 1. Read computer commands
  checkSerialCommands();

  // 2. Read pH sensor continuously
  if (now - samplingTime >= samplingInterval)
  {
    samplingTime = now;

    pHArray[pHArrayIndex] = analogRead(SensorPin);
    pHArrayIndex++;

    if (pHArrayIndex >= ArrayLenth)
    {
      pHArrayIndex = 0;
    }

    if (sampleCount < ArrayLenth)
    {
      sampleCount++;
    }

    if (sampleCount == ArrayLenth)
    {
      voltage =
        avergearray(pHArray, ArrayLenth) * 5.0 / 1024.0;

      // Keep original calibration formula
      pHValue = 14.2749 * voltage + Offset;
    }
  }

  // 3. Pump master switch
  if (!masterSwitch)
  {
    // Pump control completely disabled
    stopPumps();
    pumpActive = false;
  }
  else
  {
    // 4. Stop running pump after 500 ms
    if (pumpActive &&
        now - pumpStartTime >= pumpRunTime)
    {
      stopPumps();

      pumpActive = false;
      nextControlTime = now + mixingTime;

      Serial.println("Pump OFF - Mixing...");
    }

    // 5. Automatic pH control
    if (sampleCount == ArrayLenth &&
        !pumpActive &&
        (long)(now - nextControlTime) >= 0)
    {
      if (pHValue < pH_Min)
      {
        // Too acidic -> Add alkali
        stopPumps();

        digitalWrite(AlkaliPump, HIGH);

        pumpActive = true;
        pumpStartTime = now;

        Serial.println("pH LOW - Alkali pump ON");
      }

      else if (pHValue > pH_Max)
      {
        // Too alkaline -> Add acid
        stopPumps();

        digitalWrite(AcidPump, HIGH);

        pumpActive = true;
        pumpStartTime = now;

        Serial.println("pH HIGH - Acid pump ON");
      }

      else
      {
        stopPumps();

        nextControlTime = now + 1000;
      }
    }
  }

  // 6. Serial Monitor output
  if (now - printTime >= printInterval)
  {
    printTime = now;

    if (sampleCount == ArrayLenth)
    {
      Serial.print("Voltage: ");
      Serial.print(voltage, 3);

      Serial.print(" V | pH: ");
      Serial.print(pHValue, 2);

      Serial.print(" | Master: ");
      Serial.print(masterSwitch ? "ON" : "OFF");

      Serial.print(" | Acid: ");
      Serial.print(digitalRead(AcidPump));

      Serial.print(" | Alkali: ");
      Serial.println(digitalRead(AlkaliPump));
    }
    else
    {
      Serial.print("Collecting samples: ");
      Serial.println(sampleCount);
    }

    digitalWrite(LED, !digitalRead(LED));
  }
}

// ---------- Computer command handler ----------

void checkSerialCommands()
{
  while (Serial.available() > 0)
  {
    char incoming = Serial.read();

    if (incoming == '\n' || incoming == '\r')
    {
      serialCommand.trim();
      serialCommand.toUpperCase();

      if (serialCommand == "ON")
      {
        masterSwitch = true;

        // Start control only after a fresh mixing delay
        nextControlTime = millis() + mixingTime;

        Serial.println("MASTER SWITCH ON");
        Serial.println("Automatic pump control enabled.");
      }

      else if (serialCommand == "OFF")
      {
        masterSwitch = false;

        stopPumps();
        pumpActive = false;

        Serial.println("MASTER SWITCH OFF");
        Serial.println("Both pumps stopped.");
        Serial.println("pH monitoring continues.");
      }

      else if (serialCommand == "STATUS")
      {
        Serial.println("----- SYSTEM STATUS -----");

        Serial.print("Master: ");
        Serial.println(masterSwitch ? "ON" : "OFF");

        Serial.print("pH: ");
        if (sampleCount == ArrayLenth)
          Serial.println(pHValue, 2);
        else
          Serial.println("Waiting for samples");

        Serial.print("Acid pump: ");
        Serial.println(digitalRead(AcidPump));

        Serial.print("Alkali pump: ");
        Serial.println(digitalRead(AlkaliPump));
      }

      else if (serialCommand.length() > 0)
      {
        Serial.println("Unknown command.");
        Serial.println("Use: ON / OFF / STATUS");
      }

      serialCommand = "";
    }
    else
    {
      // Prevent unlimited command buffer growth
      if (serialCommand.length() < 20)
      {
        serialCommand += incoming;
      }
      else
      {
        serialCommand = "";
      }
    }
  }
}

// ---------- Stop both pumps ----------

void stopPumps()
{
  digitalWrite(AcidPump, LOW);
  digitalWrite(AlkaliPump, LOW);
}

// ---------- Original pH averaging function ----------

double avergearray(int* arr, int number)
{
  int i;
  int max, min;
  double avg;
  long amount = 0;

  if (number <= 0)
  {
    return 0;
  }

  if (number < 5)
  {
    for (i = 0; i < number; i++)
    {
      amount += arr[i];
    }

    return (double)amount / number;
  }

  if (arr[0] < arr[1])
  {
    min = arr[0];
    max = arr[1];
  }
  else
  {
    min = arr[1];
    max = arr[0];
  }

  for (i = 2; i < number; i++)
  {
    if (arr[i] < min)
    {
      amount += min;
      min = arr[i];
    }
    else if (arr[i] > max)
    {
      amount += max;
      max = arr[i];
    }
    else
    {
      amount += arr[i];
    }
  }

  avg = (double)amount / (number - 2);

  return avg;
}
