# คู่มือตั้งค่า Firebase สำหรับ Board Game Turn Timer

คู่มือนี้พาทดสอบ **เว็บ → Firebase → เครื่องจำลอง** บน Windows โดยยังไม่ต้องมี ESP32 หรือโมดูลปุ่ม เมื่ออุปกรณ์ครบ ทีม NET จะนำ ESP32 มาแทนเครื่องจำลอง

## ภาพรวมและสิ่งที่ต้องมี

```text
ตอนทดสอบ:  เว็บ ↔ Firebase Realtime Database ↔ fake_device.py
ระบบจริง:  เว็บ ↔ Firebase ↔ ESP32 ↔ STM32 ↔ ปุ่ม/encoder
```

Firebase ในงานนี้เก็บสถานะและประวัติเกม และเป็นตัวกลางส่งค่าตั้ง/คำสั่ง เว็บคำนวณสถิติจากประวัติ ส่วน STM32 เป็นเจ้าของตรรกะเกมจริง ดูรายละเอียดข้อมูลที่ [Cloud Contract](../docs/cloud.md)

เตรียม:

- บัญชี Google และอินเทอร์เน็ต; สิทธิ์สร้าง project หรือสิทธิ์ใช้ project ของทีม
- Node.js LTS และ Python 3 บนคอม ทดสอบใน VS Code Terminal ด้วย `node --version`, `npm --version`, `python --version` หาก `python` ใช้ไม่ได้แต่ติดตั้ง Python Launcher แล้ว ให้ใช้ `py` แทน `python` ในคู่มือนี้
- Repository นี้ในเครื่อง และโฟลเดอร์ `web` ที่รัน `npm install` แล้ว
- หาก NET สร้าง Firebase ของทีมไว้แล้ว ให้ขอสิทธิ์และประสานก่อน **อย่าสร้างหรือแก้ project ซ้ำโดยไม่ตกลงกัน** แนะนำ project แยกสำหรับทดลอง เพราะตัวจำลองเขียนข้อมูลจริงและอาจรบกวนอุปกรณ์/เว็บของทีม

**สำคัญ:** Rules ใน repo ใช้สำหรับพัฒนา ผู้ใช้ที่ลงชื่อเข้าใช้แบบ anonymous คนใดก็อ่านและเขียนข้อมูลเกมได้ ไม่ใช่ระบบที่ป้องกันคนทั่วไป หากเปิดใช้ anonymous และเผยแพร่เว็บ คนอื่นอาจแก้ข้อมูลหรือส่งคำสั่งถึงเครื่องได้ จึงใช้เฉพาะข้อมูลทดสอบ และให้ทีม NET/LEAD ทบทวนสิทธิ์ก่อนเปิดใช้งานจริง

## 1. สร้างหรือเลือก Firebase project

1. เข้า [Firebase Console](https://console.firebase.google.com/) และลงชื่อเข้าใช้ Google
2. ถ้าใช้ของทีม เลือก project ที่ทีมยืนยัน แล้วข้ามไปข้อ 2
3. ถ้าสร้าง project ทดสอบใหม่ เลือก **Create a project** / **Add project** ตั้งชื่อ เช่น `turn-timer-test` แล้วทำตามหน้าจอ ชื่อเมนูอาจต่างกันตามเวอร์ชัน
4. Google Analytics ไม่จำเป็นต่อเว็บนี้ เลือกไม่เปิดได้ ตรวจแผนบริการและ quota ก่อนยืนยัน ไม่จำเป็นต้องเชื่อม billing เพื่อทำตามคู่มือพื้นฐานนี้
5. เมื่อสร้างเสร็จ เปิด **Project settings → General** จด **Project ID** จริงไว้ อย่าสับสนกับชื่อ project ที่แสดง

## 2. สร้าง Realtime Database

1. ในเมนู Firebase เลือก **Build → Realtime Database** (บางหน้าจออยู่ใน **Databases & Storage → Realtime Database**) ไม่ใช่ Cloud Firestore
2. กด **Create Database** เลือก location ที่ทีมตกลงกัน เช่น region ใกล้ผู้ใช้ ตรวจ location ให้แน่ใจก่อนสร้าง
3. เลือก **Locked mode** เพื่อเริ่มแบบปฏิเสธการเข้าถึง แล้วกดสร้าง เราจะใส่ rules ของงานในขั้นถัดไป ไม่ต้องเปิด test mode สาธารณะ
4. ที่แท็บ **Data** คัดลอก **Database URL** เต็มจากด้านบน เช่น `https://YOUR-DB.REGION.firebasedatabase.app` หรือ `https://YOUR-DB.firebaseio.com` แล้วเก็บไว้ใช้ในข้อ 5 และ 7 ชื่อ URL จริงขึ้นอยู่กับ project และ region **อย่าเดา URL จาก project ID**

## 3. เปิด Anonymous Authentication

1. ไปที่ **Build → Authentication** หรือ **Security → Authentication**
2. หากเป็นครั้งแรก กด **Get started**
3. เลือกแท็บ **Sign-in method** → **Add new provider** หากมีปุ่มนี้ → **Anonymous**
4. เปิด **Enable** แล้วกด **Save** เว็บและเครื่องจำลองจะลงชื่อเข้าใช้แบบ anonymous โดยอัตโนมัติ ผู้ใช้ไม่ต้องกรอกอีเมลหรือรหัสผ่านในเว็บ

## 4. ใส่ Realtime Database Rules ของโปรเจกต์

> ขั้นตอนนี้เปลี่ยนสิทธิ์ของ database ที่เลือกจริง ตรวจชื่อ project/database และขอความเห็นจาก NET ก่อน โดยเฉพาะหากเป็นฐานข้อมูลร่วมของทีม

1. เปิดไฟล์ [`firebase/database.rules.json`](../firebase/database.rules.json) ใน VS Code แล้วคัดลอกเนื้อหาทั้งไฟล์
2. กลับ Firebase Console → **Realtime Database → Rules** ของ database ที่เลือก
3. แทนเนื้อหาใน editor ด้วยไฟล์ที่คัดลอก แล้วกด **Publish** ยืนยันเมื่อระบบถาม
4. ตรวจว่าไม่มี error ตอน publish Rules กำหนดว่าต้องมี `auth != null` และตรวจรูปแบบบางส่วน แต่ **ไม่ได้แยกสิทธิ์เว็บกับอุปกรณ์**: ทุก anonymous user ที่ผ่าน auth สามารถอ่าน/เขียนข้อมูลที่อนุญาตได้

ไม่ต้องเปิด `.read` หรือ `.write` เป็น `true` เพื่อแก้ปัญหา หากไม่ได้รับอนุญาต ให้ตรวจ project, database, Anonymous Auth และ error ตามข้อ 9 ก่อน

## 5. ลงทะเบียน Web app และหาค่า config

1. กลับหน้า **Project Overview** กดไอคอนเว็บ **`</>`** หรือ **Add app → Web**
2. ตั้ง app nickname เช่น `turntable-web` แล้วกด **Register app** ไม่จำเป็นต้องตั้ง Firebase Hosting ในขั้นนี้
3. จะเห็น `firebaseConfig` ซึ่งมีค่าเช่น `apiKey`, `authDomain`, `projectId`, `appId` ถ้าปิดหน้านี้ไปแล้ว เปิด **Project settings → General → Your apps** เลือก Web app และดู **SDK setup and configuration → Config**
4. `databaseURL` อาจไม่ปรากฏใน config ให้ใช้ URL ที่คัดลอกจาก **Realtime Database → Data** ในข้อ 2 แทน ต้องเป็น database เดียวกับที่ใส่ rules
5. ไม่ต้องคัดลอกโค้ด `initializeApp(...)` ไปวางเพิ่ม เว็บนี้มี Firebase SDK และโค้ดเชื่อมต่ออยู่แล้วใน `web/src/firebase.js`

## 6. ใส่ค่าในเว็บและเปิดเว็บ

ใน VS Code เปิด Terminal ที่ **repository root** (`embedded-system`) แล้วรัน หากมี `web/.env.local` อยู่แล้ว ให้ข้าม `Copy-Item` เพื่อไม่ให้ทับไฟล์เดิม:

```powershell
cd web
npm install
Copy-Item .env.example .env.local
code .env.local
```

หากคำสั่ง `code` ไม่พร้อมใช้งาน ให้เปิดไฟล์ `web/.env.local` จาก VS Code Explorer

แทนค่าตัวอย่าง **ทุกบรรทัด** ด้วยค่าจริงของ project เดียวกัน โดยไม่ใส่ `< >`:

```dotenv
VITE_FIREBASE_API_KEY=YOUR_WEB_API_KEY
VITE_FIREBASE_AUTH_DOMAIN=YOUR_PROJECT.firebaseapp.com
VITE_FIREBASE_DATABASE_URL=https://YOUR_ACTUAL_DATABASE_URL
VITE_FIREBASE_PROJECT_ID=YOUR_PROJECT_ID
VITE_FIREBASE_APP_ID=YOUR_WEB_APP_ID
```

| ตัวแปร | ค่าที่ต้องนำมาใส่ |
| --- | --- |
| `VITE_FIREBASE_API_KEY` | `apiKey` จาก Web app config |
| `VITE_FIREBASE_AUTH_DOMAIN` | `authDomain` จาก Web app config |
| `VITE_FIREBASE_DATABASE_URL` | URL เต็มจาก Realtime Database → Data |
| `VITE_FIREBASE_PROJECT_ID` | `projectId` จาก Web app config |
| `VITE_FIREBASE_APP_ID` | `appId` ของ Web app จาก config ไม่ใช่ project ID |

บันทึกไฟล์ แล้วใน Terminal ที่อยู่ใน `web` รัน:

```powershell
npm run dev
```

เปิด URL ที่ Terminal แสดง เช่น `http://localhost:5173` แล้วเลือก **ปกติ · Firebase** ถ้าเพิ่งแก้ `.env.local` ขณะ Vite ทำงานอยู่ ให้กด `Ctrl+C` แล้ว `npm run dev` ใหม่

`.env.local` อยู่ใน `.gitignore` อย่า commit หรือส่งไฟล์นี้ให้คนอื่นโดยไม่จำเป็น ค่า `VITE_...` จะถูกฝังใน JavaScript ที่ส่งถึง browser จึง **ไม่ใช่ที่เก็บความลับ** Firebase Web API key ใช้ระบุ project ไม่ใช่รหัสผ่าน; ความปลอดภัยต้องพึ่ง Authentication และ Rules อย่าใส่ service-account private key, รหัสผ่าน Wi-Fi หรือ token ในไฟล์นี้

**เครื่องออฟไลน์ตอนนี้อาจเป็นปกติ:** เว็บเชื่อม Firebase ได้แต่ยังไม่มีเครื่องหรือเครื่องจำลองส่ง `/device/status` จึงยังไม่แสดงออนไลน์ ขั้นต่อไปจะสร้างข้อมูลทดสอบ

## 7. ทดสอบโดยไม่ใช้บอร์ดและ ESP32

เปิด Terminal **อีกหน้าต่าง** ที่ repository root โดยปล่อย `npm run dev` ทำงานในหน้าต่างแรก แทนค่าในคำสั่งด้วย Database URL จากข้อ 2 และ Web API key จากข้อ 5:

```powershell
python tools\fake_device.py --firebase "https://YOUR_ACTUAL_DATABASE_URL" --api-key "YOUR_WEB_API_KEY"
```

นี่คือโหมด interactive ไม่ต้องใส่ `--auto` ตัวจำลองเขียนข้อมูลและลบคำสั่งลง **database จริง** ใช้ project ทดสอบเท่านั้น Terminal ควรแสดง `STM> STATE,...` เป็นระยะ ถ้าเห็น `firebase write failed` หรือ `firebase poll failed` ดูข้อ 9

ทำตามลำดับ:

1. หน้า **Game** ของเว็บเลือก **ปกติ · Firebase** และรอ **เครื่องออนไลน์** โดยปกติตัวจำลองส่งสถานะทุก 1 วินาที
2. ในส่วนตั้งค่า เลือก 2 คน ใส่ชื่อทั้งสอง ตั้งเวลา 20 วินาที แล้วกด **บันทึกการตั้งค่า**
3. รอจนสถานะเป็น **พร้อมเริ่มเกม / READY**: เว็บเขียน `/device/config` แล้วตัวจำลองอ่านไปประมวลผล ไม่ใช่ว่าการบันทึกหมายถึงเครื่องรับค่าทันที
4. กด **เริ่มเกม** รอให้สถานะเป็น RUN และเวลาเริ่มลด กด **หยุดชั่วคราว** ตรวจว่าเวลาไม่ลด แล้วกด **เล่นต่อ**
5. กลับไป Terminal ของ `fake_device.py` พิมพ์ `n` แล้วกด Enter เพื่อจำลองปุ่มจบเทิร์น ตรวจชื่อผู้เล่นเปลี่ยนและมีข้อความ `TURN,...` ใน Terminal กด `n` ซ้ำได้เพื่อเพิ่มข้อมูล
6. พิมพ์ `e` แล้ว Enter เพื่อจบเกม เลือกหน้า **Stats** ตรวจกราฟและจำนวนเทิร์น
7. พิมพ์ `q` แล้ว Enter เพื่อหยุดเครื่องจำลอง หลังไม่มีสถานะใหม่เกิน 5 วินาที เว็บควรแสดง **เครื่องออฟไลน์** หยุดเว็บด้วย `Ctrl+C` ใน Terminal แรกเมื่อเสร็จ

ตรวจข้อมูลใน Console ได้ที่ **Realtime Database → Data**:

| ตำแหน่ง | สิ่งที่คาดว่าจะเห็น |
| --- | --- |
| `/device/config` | จำนวนผู้เล่น เวลาต่อเทิร์น และชื่อที่บันทึกจากเว็บ |
| `/device/status` | สถานะ ผู้เล่น และเวลาที่ตัวจำลองส่งล่าสุด |
| `/device/command` | คำสั่งจากเว็บ อาจเห็นเพียงชั่วครู่ เพราะตัวจำลองอ่านแล้วลบ |
| `/games/{game_id}/turns` | ข้อมูล `t001`, `t002` ฯลฯ หลังจบเทิร์น |

ถ้าต้องการให้เล่นเอง ใส่ `--auto` ต่อท้ายคำสั่ง แต่โหมดนี้เริ่มเกมเองและไม่รับ `n`/`e` จาก stdin เมื่อใช้ `--firebase` ให้หยุดด้วย `Ctrl+C` ไม่ควรใช้ `--speed` ตอนตรวจความเที่ยงตรงของเวลาบนเว็บ เพราะเวลาจำลองจะเดินเร็วกว่าจริง

คำสั่งใช้ช่อง `/device/command` เดียว เว็บจะไม่เขียนทับคำสั่งที่รออยู่ การส่งสำเร็จแปลว่า **เขียนลง Firebase แล้ว** ไม่ใช่ยืนยันว่าบอร์ดทำสำเร็จ ให้รอสถานะเปลี่ยนจริง เครื่องจำลองไม่ใช่หลักฐานว่า firmware หรือ hardware ทำงานแล้ว

## 8. เชื่อมกับทีมและเผยแพร่เว็บเมื่อพร้อม

- **WEB + NET:** ยืนยัน project ID, Database URL, rules และโครงสร้าง `/device` กับ `/games` เดียวกันตาม [Cloud Contract](../docs/cloud.md) อย่าเปิดเครื่องจำลองและ ESP32 เขียน `/device/status` พร้อมกันใน database เดียว
- **EMB + NET:** STM32 ส่ง `STATE`, `START`, `TURN`, `END` ผ่าน USART1 ให้ ESP32 ตาม [Protocol](../docs/protocol.md); ESP32 เป็นผู้แปลงและเขียนลง Firebase รวมถึงรับ `/device/config` และ `/device/command` ส่งกลับ STM32
- **WEB:** ไม่ต้องแก้เว็บใหม่เมื่อเปลี่ยนจากตัวจำลองเป็น ESP32 หากทีมส่งข้อมูลตรง contract แต่ต้องทดสอบ end-to-end กับของจริงอีกครั้ง

**เผยแพร่ Firebase Hosting เป็นทางเลือก** ทำเฉพาะเมื่อทีมอนุญาต เพราะคำสั่ง deploy ทำให้เว็บเข้าถึงได้จริง:

1. ติดตั้ง [Firebase CLI](https://firebase.google.com/docs/cli) บนเครื่อง เช่น `npm install -g firebase-tools` และตรวจ `firebase --version`
2. ใน Terminal ที่ `web` ตรวจว่า `.env.local` ชี้ไป project ที่ตั้งใจ แล้วรัน `npm run build` Vite ใส่ค่าที่ใช้ตอน build ลงเว็บ
3. กลับไป repository root ด้วย `cd ..` แล้วรัน:

   ```powershell
   firebase login
   firebase deploy --only hosting --project YOUR_PROJECT_ID
   ```

4. ยืนยัน project ID ที่ตรงกับ `.env.local` ก่อน deploy และเปิด Hosting URL ที่ CLI แสดง ไฟล์ [`firebase.json`](../firebase.json) ตั้ง Hosting ให้ใช้ `web/dist` แล้ว ไม่ต้อง `firebase init` ทับไฟล์เดิม
5. หากแก้ `.env.local` หรือโค้ด ต้อง build และ deploy ใหม่ ตรวจ Authentication/Rules ก่อนแชร์ URL สาธารณะ

## 9. ถ้าไม่ทำงาน

| อาการ | ตรวจสอบ |
| --- | --- |
| `ยังตั้งค่า Firebase ไม่ครบ` | `.env.local` อยู่ใน `web` และใส่ค่าจริงครบทั้ง 5 ตัว ไม่เหลือ `<...>` หรือ `AIza...`; restart Vite |
| `auth/operation-not-allowed` | เปิด Anonymous provider ใน **Authentication → Sign-in method** ของ project เดียวกัน |
| `auth/invalid-api-key` หรือ key ใช้ไม่ได้ | ตรวจ Web `apiKey` และ project; ตรวจข้อจำกัด API key หากทีมตั้งไว้ โดยเฉพาะเมื่อเรียก Auth REST ผ่าน Python |
| `Permission denied` / `PERMISSION_DENIED` | ตรวจ Anonymous Auth, project และ Realtime Database URL; ตรวจว่า publish rules จากไฟล์ของทีมไปยัง database ที่ใช้อยู่แล้ว |
| `firebase write failed` / `firebase poll failed` | อ่าน error ใน Terminal ตรวจอินเทอร์เน็ต, URL, API key, Authentication และ Rules ตัวจำลองยังอาจพิมพ์ `STM>` แม้เขียน cloud ไม่สำเร็จ |
| เว็บเชื่อม Firebase แต่บอร์ดออฟไลน์ | เปิดเครื่องจำลองหรือ ESP32 ให้ส่ง `STATE` ไป database เดียวกัน ตรวจ `/device/status/updated_at`; เว็บถือว่าออฟไลน์หลังข้อมูลเก่ากว่า 5 วินาที |
| บันทึกค่าหรือส่งคำสั่งแล้วเครื่องไม่เปลี่ยน | ตรวจว่าเครื่อง/ตัวจำลองออนไลน์และอยู่ในสถานะที่รับคำสั่งได้ ดู Terminal และ `/device/config`, `/device/command`, `/device/status`; ห้ามถือว่าการเขียน database คือ ACK จาก STM32 |
| ปุ่มควบคุมค้างเพราะมีคำสั่งรอ | ตรวจว่า ESP32/ตัวจำลองกำลังฟัง database เดียวกัน ก่อนจัดการข้อมูลค้างให้ประสานทีม; อย่าลบหรือแก้ข้อมูลร่วมโดยไม่ตรวจผลกระทบ |
| `python` หรือ `firebase` ไม่รู้จักคำสั่ง | ติดตั้ง Python / Firebase CLI ตามขั้นตอนที่เกี่ยวข้อง แล้วเปิด Terminal ใหม่; ลอง `py` แทน `python` บน Windows |

เอกสารอ้างอิง: [Firebase Web setup](https://firebase.google.com/docs/web/setup), [Realtime Database](https://firebase.google.com/docs/database/web/start), [Anonymous Auth](https://firebase.google.com/docs/auth/web/anonymous-auth)
