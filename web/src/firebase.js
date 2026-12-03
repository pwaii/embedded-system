import { initializeApp } from 'firebase/app';
import { signInAnonymously, getAuth } from 'firebase/auth';
import { getDatabase, onValue, ref, runTransaction, serverTimestamp, set } from 'firebase/database';

const config = {
  apiKey: import.meta.env.VITE_FIREBASE_API_KEY,
  authDomain: import.meta.env.VITE_FIREBASE_AUTH_DOMAIN,
  databaseURL: import.meta.env.VITE_FIREBASE_DATABASE_URL,
  projectId: import.meta.env.VITE_FIREBASE_PROJECT_ID,
  appId: import.meta.env.VITE_FIREBASE_APP_ID,
};

export async function connectFirebase(onData, onError) {
  if (Object.values(config).some((value) => !value || value.includes('<') || value === 'AIza...')) {
    throw new Error('ยังตั้งค่า Firebase ไม่ครบ ตรวจสอบไฟล์ web/.env.local แล้วเริ่มเซิร์ฟเวอร์ใหม่');
  }
  const app = initializeApp(config);
  await signInAnonymously(getAuth(app));
  const db = getDatabase(app);
  const subscriptions = [
    ['status', 'device/status'],
    ['config', 'device/config'],
    ['command', 'device/command'],
    ['games', 'games'],
    ['offset', '.info/serverTimeOffset'],
    ['connected', '.info/connected'],
  ].map(([key, path]) => onValue(ref(db, path), (snapshot) => onData(key, snapshot.val()), onError));
  return {
    close: () => subscriptions.forEach((unsubscribe) => unsubscribe()),
    saveConfig: (value) => set(ref(db, 'device/config'), { ...value, updated_at: serverTimestamp() }),
    command: async (cmd) => {
      const result = await runTransaction(ref(db, 'device/command'), (current) => (
        current === null ? { cmd, ts: serverTimestamp() } : undefined
      ));
      if (!result.committed) throw new Error('มีคำสั่งก่อนหน้ารอเครื่องรับอยู่ กรุณาลองอีกครั้ง');
    },
  };
}
