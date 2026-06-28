#include <Wire.h>
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Adafruit_ADS1X15.h> 
#include <Preferences.h>

#define SCREEN_WIDTH 128
#define SCREEN_HEIGHT 64
Adafruit_SSD1306 display(SCREEN_WIDTH, SCREEN_HEIGHT, &Wire, -1);
Adafruit_ADS1115 ads; 
Preferences preferences;

// --- พินควบคุม (ปรับตามบอร์ด ESP32 ของคุณ) ---
#define WAKE_UP_PIN 33   
#define CAL_PIN 32       
#define CURRENT_MA 100.0 // กระแสจาก LM317 (100mA)

// --- ตัวแปรระบบ ---
unsigned long lastActiveTime = 0;
const unsigned long TIMEOUT_LIMIT = 60000; // 1 นาทีปิดจอ
bool isDisplayOn = true;
float calOffset = 0.0;

void setup() {
  Serial.begin(115200);
  pinMode(WAKE_UP_PIN, INPUT_PULLUP);
  pinMode(CAL_PIN, INPUT_PULLUP);

  if(!display.begin(SSD1306_SWITCHCAPVCC, 0x3C)) {
    for(;;);
  }
  
  if (!ads.begin(0x48)) {
    display.clearDisplay();
    display.setTextColor(WHITE);
    display.setCursor(10, 25);
    display.print("ADS1115 NOT FOUND!");
    display.display();
    while (1); 
  }

  // ดึงค่า Calibrate ที่เคยบันทึกไว้
  preferences.begin("milliohm", false);
  calOffset = preferences.getFloat("offset", 0.0);

  display.clearDisplay();
  display.setTextColor(WHITE);
  lastActiveTime = millis();
}

void loop() {
  // --- 1. วิเคราะห์ย่านวัด (Auto-Range Logic) ---
  // เริ่มต้นเช็คด้วย Gain 2 (รับแรงดันได้ถึง 2.048V) เพื่อให้วัด 3.3 Ohm ได้
  ads.setGain(GAIN_TWO); 
  float multiplier = 0.0625F;
  
  int16_t check_raw = ads.readADC_Differential_0_1();
  float check_mv = check_raw * multiplier;

  // เงื่อนไขสายลอย (Open Circuit): 
  // ถ้าแรงดันพุ่งเกิน 1000mV (1V) แสดงว่าไม่มีการต่อชิ้นงาน
  // (3.3 Ohm จะได้แรงดัน 330mV ซึ่งจะไม่ติดเงื่อนไขนี้)
  bool isOpenCircuit = (abs(check_raw) >= 32000) || (check_mv > 1000.0) || (check_mv < -150.0);

  // --- 2. ระบบ Smart Wake-up ---
  if (digitalRead(WAKE_UP_PIN) == LOW || digitalRead(CAL_PIN) == LOW) {
    if (!isDisplayOn) {
      display.ssd1306_command(SSD1306_DISPLAYON);
      isDisplayOn = true;
    }
    lastActiveTime = millis();
  }
  
  // ปลุกจออัตโนมัติเมื่อเริ่มหนีบชิ้นงาน (แรงดัน > 1mV)
  if (!isOpenCircuit && !isDisplayOn && abs(check_mv) > 1.0) {
    display.ssd1306_command(SSD1306_DISPLAYON);
    isDisplayOn = true;
    lastActiveTime = millis();
  }

  // --- 3. การวัดละเอียด (เมื่อหน้าจอเปิดอยู่) ---
  if (isDisplayOn) {
    
    // เลือก Gain ที่ดีที่สุดสำหรับค่านั้นๆ
    if (abs(check_mv) < 200.0) {
      // ถ้าค่าต่ำ (เช่น 24mOhm) ให้ใช้ Gain 16 (ละเอียดสุด)
      ads.setGain(GAIN_SIXTEEN);
      multiplier = 0.0078125F;
    } else {
      // ถ้าค่าสูง (เช่น 3.3 Ohm) ให้ใช้ Gain 2 ต่อไป
      ads.setGain(GAIN_TWO);
      multiplier = 0.0625F;
    }

    // อ่านเฉลี่ย 50 ครั้งเพื่อความนิ่งสูงสุด
    float sum_mv = 0;
    for(int i=0; i<50; i++) {
      sum_mv += ads.readADC_Differential_0_1() * multiplier;
    }
    float voltage_mv = sum_mv / 50.0;
    
    // คำนวณค่าความต้านทาน
    float raw_mOhm = (voltage_mv / CURRENT_MA) * 1000.0;
    float final_mOhm = raw_mOhm - calOffset;
    
    // ป้องกันค่าติดลบโชว์บนจอ (ถ้าไม่อยากให้โชว์ลบเลยให้เปิดบรรทัดล่าง)
    // if (final_mOhm < 0) final_mOhm = 0;

    // ระบบ Zero Calibrate (ปุ่มพิน 32)
    if (digitalRead(CAL_PIN) == LOW && !isOpenCircuit) {
      calOffset = raw_mOhm;
      preferences.putFloat("offset", calOffset);
      display.clearDisplay();
      display.setTextSize(1);
      display.setCursor(30, 30);
      display.print("ZERO CAL...");
      display.display();
      delay(1000);
      return; 
    }

    // ต่อเวลาหน้าจอถ้ายังมีการวัดอยู่
    if (!isOpenCircuit && abs(check_mv) > 1.0) {
      lastActiveTime = millis();
    }

    // --- 4. การแสดงผลหน้าจอ ---
    display.clearDisplay();
    display.setTextSize(1);
    display.setCursor(0, 0);
    display.print(" MILLIOHM METER V107");
    display.drawLine(0, 10, 128, 10, WHITE);

    if (isOpenCircuit) {
      display.setTextSize(2);
      display.setCursor(12, 30);
      display.print("OPEN/OVER");
    } else {
      String valStr;
      String unitStr;
      
      if (final_mOhm >= 1000.0) {
        valStr = String(final_mOhm / 1000.0, 2); // แสดงเป็น Ohm เช่น 3.30
        unitStr = "OHM";
      } else {
        valStr = String((int)final_mOhm);      // แสดงเป็น mOhm เช่น 24
        unitStr = "mOhm";
      }

      // จัดวางตัวเลขกึ่งกลางจอ
      int16_t x1, y1;
      uint16_t w, h;
      display.setTextSize(4);
      display.getTextBounds(valStr, 0, 0, &x1, &y1, &w, &h);
      display.setCursor((SCREEN_WIDTH - w) / 2, 20);
      display.print(valStr);

      display.setTextSize(1);
      display.setCursor((SCREEN_WIDTH - 25) / 2, 54);
      display.print(unitStr);
    }

    // แถบ Progress Bar ด้านล่าง (แสดงเวลาที่เหลือก่อนจอดับ)
    int barWidth = map(millis() - lastActiveTime, 0, TIMEOUT_LIMIT, 128, 0);
    display.fillRect(0, 63, max(0, barWidth), 1, WHITE);
    display.display();
  }

  // --- 5. ระบบปิดจออัตโนมัติเมื่อไม่มีการใช้งาน ---
  if (millis() - lastActiveTime > TIMEOUT_LIMIT && isDisplayOn) {
    display.ssd1306_command(SSD1306_DISPLAYOFF);
    isDisplayOn = false;
  }

  delay(20);
}