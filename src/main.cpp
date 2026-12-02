#include <Arduino.h>
#include <TM1637Display.h>

/* Hardware configuration */
const int CLK_PIN = 18;
const int DIO_PIN = 19;
const int SET_PIN = 21;
const int PLUS_PIN = 22;
const int LED_PIN = 23;
const int BUZZER_PIN = 26;

/* Timing constants */
unsigned long lastTimeUpdate = 0;
const unsigned long TIME_INTERVAL = 60000;

bool blinkPhase = true;
unsigned long lastBlinkUpdate = 0;
const unsigned long BLINK_INTERVAL = 500;

bool displayDirty = true;

const unsigned long DEBOUNCE_TIME = 20;
const unsigned long PRESS_TIME = 1200;
const unsigned long HOLD_INTERVAL = 100;

unsigned long stateEnterTime = 0;

const unsigned long SHOW_ALARM_TIMEOUT = 5000;
const unsigned long EDIT_TIMEOUT = 10000;

const int BUZZER_CHANNEL = 0;

enum State {
    SHOW_TIME,
    SHOW_ALARM,
    SET_TIME_HOUR,
    SET_TIME_MINUTE,
    SET_ALARM_HOUR,
    SET_ALARM_MINUTE,
};

enum DisplayMode {
    DISPLAY_NORMAL,
    DISPLAY_BLINK_HOUR,
    DISPLAY_BLINK_MINUTE,
};

enum ButtonEvent {
    NONE,
    CLICK,
    PRESS,
    HOLD,
};

struct Button {
    int pin;
    int lastRawState;
    int stableState;
    unsigned long lastDebounceTime;

    unsigned long pressStartTime;
    bool longPressReported;
    unsigned long lastHoldTime;
};

struct Button setButton = {SET_PIN, HIGH, HIGH, 0};
struct Button plusButton = {PLUS_PIN, HIGH, HIGH, 0};

State currentState = SHOW_TIME;

struct Time {
    int hour;
    int minute;
};

struct Time clockTime = {12, 0};
struct Time alarmTime = {12, 2};
struct Time editTime;

enum AlarmState {
    ALARM_ENABLED,
    ALARM_DISABLED,
    ALARM_RINGING,
    ALARM_COOLDOWN,
};

AlarmState alarmState = ALARM_DISABLED;
unsigned long alarmStartTime;

const uint8_t AL_SEGMENTS[] = {
    0,
    0b01110111, // A
    0b00111000, // L
    0,
};

/* Alarm melody */
// Francisco Tárrega – "Gran Vals" (1902, public domain), known as the Nokia tune.
// Frequency (Hz), duration (ms)
struct Note {
    uint16_t frequency;
    uint16_t duration;
};

#define NOTE_CS4 277
#define NOTE_D4  294
#define NOTE_E4  330
#define NOTE_FS4 370
#define NOTE_GS4 415
#define NOTE_A4  440
#define NOTE_B4  494
#define NOTE_CS5 554
#define NOTE_D5  587
#define NOTE_E5  659

const Note alarmMelody[] = {
    {NOTE_E5,  150},
    {NOTE_D5,  150},
    {NOTE_FS4, 300},
    {NOTE_GS4, 300},

    {NOTE_CS5, 150},
    {NOTE_B4,  150},
    {NOTE_D4,  300},
    {NOTE_E4,  300},

    {NOTE_B4,  150},
    {NOTE_A4,  150},
    {NOTE_CS4, 300},
    {NOTE_E4,  300},

    {NOTE_A4,  600},

    {0, 1000}
};

const int melodyLength =
    sizeof(alarmMelody) / sizeof(alarmMelody[0]);

bool melodyPlaying = false;
int currentNote = 0;
unsigned long noteStartTime = 0;

/* Display */
TM1637Display display(CLK_PIN, DIO_PIN);

/* Helper functions */
void showHHMM(const Time &time, DisplayMode displayMode, bool showColon) {
    uint8_t data[4];

    data[0] = display.encodeDigit(time.hour / 10);
    data[1] = display.encodeDigit(time.hour % 10);
    data[2] = display.encodeDigit(time.minute / 10);
    data[3] = display.encodeDigit(time.minute % 10);

    if (time.hour < 10) {
        data[0] = 0;
    }

    switch (displayMode) {
        case DISPLAY_NORMAL:
            break;

        case DISPLAY_BLINK_HOUR:
            if (!blinkPhase) {
                data[0] = 0;
                data[1] =0;
            }
            break;

        case DISPLAY_BLINK_MINUTE:
            if (!blinkPhase) {
                data[2] = 0;
                data[3] = 0;
            }
            break;
    }

    if (showColon) {
        data[1] |= 0x80;
    }

    display.setSegments(data);
}

void refreshStateTimeout() {
    stateEnterTime = millis();
}

void restartBlink() {
    blinkPhase = true;
    lastBlinkUpdate = millis();
    displayDirty = true;
}

void incrementHour(Time &time) {
    time.hour = (time.hour + 1) % 24;
    restartBlink();
}

void incrementMinute(Time &time) {
    time.minute = (time.minute + 1) % 60;
    restartBlink();
}

void toggleAlarm() {
    switch(alarmState) {
        case ALARM_DISABLED:
            alarmState = ALARM_ENABLED;
            break;

        case ALARM_ENABLED:
            alarmState = ALARM_DISABLED;
            break;

        case ALARM_RINGING:
            break;

        case ALARM_COOLDOWN:
            alarmState = ALARM_DISABLED;
            break;

            default: break;
    }
}

/* Melody player */
// ledcWriteTone() already sets 50 % duty (loudest for a passive buzzer),
// so no extra ledcWrite() after it.
void playNote(uint16_t frequency) {
    if (frequency == 0)
        ledcWrite(BUZZER_CHANNEL, 0);
    else
        ledcWriteTone(BUZZER_CHANNEL, frequency);
}

void startMelody() {
    melodyPlaying = true;
    currentNote = 0;
    noteStartTime = millis();

    playNote(alarmMelody[0].frequency);
}

void stopMelody() {
    melodyPlaying = false;
    ledcWrite(BUZZER_CHANNEL, 0);
}

void updateBuzzer() {

    if (!melodyPlaying)
        return;

    unsigned long now = millis();

    if (now - noteStartTime < alarmMelody[currentNote].duration)
        return;

    currentNote++;

    if (currentNote >= melodyLength)
        currentNote = 0;

    noteStartTime = now;

    playNote(alarmMelody[currentNote].frequency);
}

void updateBlink() {
    unsigned long now = millis();
    unsigned long blinkElapsedUpdates = (now - lastBlinkUpdate)/BLINK_INTERVAL;

    if (blinkElapsedUpdates == 0) {
        return;
    }

    if (blinkElapsedUpdates % 2 != 0) {
        blinkPhase = !blinkPhase;
        displayDirty = true;
    }

    lastBlinkUpdate += blinkElapsedUpdates * BLINK_INTERVAL;
}

void updateTime(Time &time) {
    unsigned long totalMinutes;
    unsigned long now = millis();

    unsigned long elapsedMinutes;
    elapsedMinutes = (now - lastTimeUpdate)/TIME_INTERVAL;

    if (elapsedMinutes > 0) {
        totalMinutes = time.hour * 60 + time.minute + elapsedMinutes;

        totalMinutes = totalMinutes % 1440;

        time.hour = totalMinutes / 60;
        time.minute = totalMinutes % 60;

        lastTimeUpdate += elapsedMinutes * TIME_INTERVAL;
        displayDirty = true;
    }
}

void showAlarmScreen() {
    if (blinkPhase) {
        showHHMM(clockTime, DISPLAY_NORMAL, true);
    }
    else {
        display.setSegments(AL_SEGMENTS);
    }
}

void stopAlarm() {
    alarmState = ALARM_COOLDOWN;
    displayDirty = true;
    stopMelody();
}

void updateDisplay() {
    DisplayMode mode;
    const Time *currentTime = &clockTime;
    bool showColon;
    
    if (!displayDirty) {
        return;
    }

    if (alarmState == ALARM_RINGING){
        showAlarmScreen();
        displayDirty = false;
        return;
    }

    if (displayDirty) {
        switch (currentState) {
        case SHOW_TIME:
            mode = DISPLAY_NORMAL;
            showColon = blinkPhase;
            currentTime = &clockTime;
            break;

        case SHOW_ALARM:
            mode = DISPLAY_NORMAL;
            showColon = true;
            currentTime = &alarmTime;
            break;

        case SET_TIME_HOUR:
            mode = DISPLAY_BLINK_HOUR;
            showColon = true;
            currentTime = &editTime;
            break;

        case SET_TIME_MINUTE:
            mode = DISPLAY_BLINK_MINUTE;
            showColon = true;
            currentTime = &editTime;
            break;

        case SET_ALARM_HOUR:
            mode = DISPLAY_BLINK_HOUR;
            showColon = true;
            currentTime = &editTime;
            break;

        case SET_ALARM_MINUTE:
            mode = DISPLAY_BLINK_MINUTE;
            showColon = true;
            currentTime = &editTime;
            break;
            
        default: 
            return;
        }
        
        showHHMM(*currentTime, mode, showColon);
        displayDirty = false;
    }
}

ButtonEvent pollButton(Button &button) {
    int rawButtonState = digitalRead(button.pin);
    unsigned long now = millis();
    
    if (rawButtonState != button.lastRawState) {
        button.lastDebounceTime = now;
        button.lastRawState = rawButtonState;
    }

    if ((now - button.lastDebounceTime) >= DEBOUNCE_TIME) {
        if (rawButtonState != button.stableState) {
            button.stableState = rawButtonState;

            if (button.stableState == LOW) {
                button.pressStartTime = now;
                button.longPressReported = false;
            }

            if (button.stableState == HIGH) {
                bool wasLongPress = button.longPressReported;

                button.longPressReported = false;
                button.lastHoldTime = 0;

                if (!wasLongPress) {
                    return CLICK;
                }
            }
        }

        if (button.stableState == LOW) {
            if (!button.longPressReported &&
             (now - button.pressStartTime) >= PRESS_TIME) {
                button.longPressReported = true;
                button.lastHoldTime = now;
                return PRESS;
            }

            if (button.longPressReported && 
             (now - button.lastHoldTime) >= HOLD_INTERVAL) {
                button.lastHoldTime = now;
                return HOLD;
             }
        }
    }

    return NONE;
}

void changeState(State newState) {
    currentState = newState;
    stateEnterTime = millis();
    displayDirty = true;
}

/* User interface */
void handleSetButton(ButtonEvent event) {
    if (event != NONE && alarmState == ALARM_RINGING) {
        stopAlarm();
        changeState(SHOW_TIME);
        return;
    }

    switch (event) {
        case NONE:
            break;
        
        case CLICK:
            switch (currentState) {
                case SHOW_TIME:
                    changeState(SHOW_ALARM);
                    break;

                case SHOW_ALARM:
                    changeState(SHOW_TIME);
                    break;

                case SET_TIME_HOUR:
                    changeState(SET_TIME_MINUTE);
                    break;

                case SET_TIME_MINUTE:
                    clockTime = editTime;
                    lastTimeUpdate = millis();
                    changeState(SHOW_TIME);
                    break;
                
                case SET_ALARM_HOUR:
                    changeState(SET_ALARM_MINUTE);
                    break;

                case SET_ALARM_MINUTE:
                    alarmTime = editTime;
                    changeState(SHOW_ALARM);
                    break;

                default: break;
            }
            break;

        case PRESS:
            switch(currentState) {
                case SHOW_TIME:
                    editTime = clockTime;
                    changeState(SET_TIME_HOUR);
                    break;

                case SHOW_ALARM:
                    editTime = alarmTime;
                    changeState(SET_ALARM_HOUR);
                    break;

                default: break;
            }
            break;

        default: break;
    }
}

void incrementSelectedTime() {
    switch(currentState) {
        case SET_TIME_HOUR:
            incrementHour(editTime);
            break;

        case SET_TIME_MINUTE:
            incrementMinute(editTime);
            break;

        case SET_ALARM_HOUR:
            incrementHour(editTime);
            break;

        case SET_ALARM_MINUTE:
            incrementMinute(editTime);
            break;

        default: break;
    }
}

void handlePlusButton(ButtonEvent event) {
    if (event != NONE && alarmState == ALARM_RINGING) {
        stopAlarm();
        changeState(SHOW_TIME);
        return;
    }

    switch(event) {
        case NONE:
            break;

        case CLICK:
            if (currentState == SHOW_TIME ||
                currentState == SHOW_ALARM) {
                toggleAlarm();
                refreshStateTimeout();
            }
            else {
                incrementSelectedTime();
                refreshStateTimeout();
            }

            break;

        case PRESS:
            break;

        case HOLD:
            incrementSelectedTime();
            refreshStateTimeout();
            break;
            
        default: break;
    }
}

void updateLed() {
    switch(alarmState) {
        case ALARM_ENABLED:
        case ALARM_COOLDOWN:
            digitalWrite(LED_PIN, HIGH);
            break;

        case ALARM_DISABLED:
            digitalWrite(LED_PIN, LOW);
            break;

        default: break;
    }
}

State getParentState(State state) {
    switch (state) {
        case SHOW_ALARM:
            return SHOW_TIME;

        case SET_TIME_HOUR:
        case SET_TIME_MINUTE:
            return SHOW_TIME;

        case SET_ALARM_HOUR:
        case SET_ALARM_MINUTE:
            return SHOW_ALARM;

        default:
            return state;
    }
}

void updateUiTimeout(){
    unsigned long now = millis();

    switch (currentState) {
        case SHOW_ALARM:
            if ((now - stateEnterTime) >= SHOW_ALARM_TIMEOUT) {
                changeState(getParentState(currentState));
            }
            break;

        case SET_TIME_HOUR:
        case SET_TIME_MINUTE:
        case SET_ALARM_HOUR:
        case SET_ALARM_MINUTE:
            if ((now - stateEnterTime) >= EDIT_TIMEOUT) {
                changeState(getParentState(currentState));
            }
            break;

        default:
            break;
    }
}

/* Alarm */
void updateAlarm() {
    switch(alarmState) {
        case ALARM_DISABLED:
            break;

        case ALARM_ENABLED:
            if (alarmTime.hour == clockTime.hour &&
                alarmTime.minute == clockTime.minute) {
                    alarmState = ALARM_RINGING;
                    alarmStartTime = millis();
                    displayDirty = true;

                    startMelody();
                }
            break;

        case ALARM_RINGING:
            break;

        case ALARM_COOLDOWN:
            if (clockTime.hour != alarmTime.hour ||
                clockTime.minute != alarmTime.minute) {
                    alarmState = ALARM_ENABLED;
            }
            break;

        default:
            break;
    }
}

/* Setup & loop */
void setup() {
    pinMode(setButton.pin, INPUT_PULLUP);
    pinMode(plusButton.pin, INPUT_PULLUP);
    pinMode(LED_PIN, OUTPUT);
    digitalWrite(LED_PIN, LOW);
    ledcSetup(BUZZER_CHANNEL, 4000, 8);
    ledcAttachPin(BUZZER_PIN, BUZZER_CHANNEL);
    display.setBrightness(7);
}

void loop() {
    ButtonEvent setEvent = pollButton(setButton);
    ButtonEvent plusEvent = pollButton(plusButton);

    handleSetButton(setEvent);
    handlePlusButton(plusEvent);

    updateTime(clockTime);
    updateAlarm();
    updateBuzzer();
    updateBlink();
    updateDisplay();
    updateLed();
    updateUiTimeout();
}