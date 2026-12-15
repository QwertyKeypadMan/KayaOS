# KayaOS kterm.kapp — RAMFS Yazma Komutları (M8 denemesi)

Tarih: 2026-12-14 · Yedek: `backups/KTERM_WRITE_20261214_211339/`

## 1. Özet

`kterm.kapp` denemesine RAMFS üzerinde yazma yapan `touch`, `write`, `append`,
`mkdir` ve `rm` komutları eklendi. `mkdir`/`rm` için iki yeni RAMFS syscall
action'ı (`KAYA_FS_MKDIR=408`, `KAYA_FS_REMOVE=409`) ve `libkaya` sarmalayıcıları
(`kaya_mkdir`, `kaya_remove`) eklendi. Mevcut Linux/Windows KayaOS mimarisi
değiştirilmedi; AHCI/disk entegrasyonuna dokunulmadı, model RAMFS olarak kaldı.

## 2. Tamamlanan özellikler (kaynak + test doğrulamalı)

| Özellik | Uygulama | Doğrulama |
|---|---|---|
| `touch <dosya>` | `KAYA_O_WRONLY \| KAYA_O_CREAT` ile açar/kapatır; mevcut dosyanın boyutunu korur | İlk oluşturma `size=0`, mevcut dosyada `size=10` korundu, argümansız ve dizin hedefinde `rc=-1` |
| `write <dosya> <metin>` | `O_WRONLY\|O_CREAT\|O_TRUNC`; metin sonuna kadar (boşluklu) tek parça | `merhaba` → 7 B, `iki kelime` → 10 B (truncate + boşluk), `rc=0` |
| `append <dosya> <metin>` | `O_WRONLY\|O_CREAT\|O_APPEND` | 7 B dosyaya `dunya` → 12 B, `rc=0` |
| `mkdir <dizin>` | `KAYA_FS_MKDIR` → `ramfs_mkdir(0, path)` | `testdir`, `testdir/alt` başarılı; mevcut dizin, olmayan ebeveyn (`yok/alt`) ve `/` reddedildi (`rc<0`, komut `rc=-1`) |
| `rm <yol>` | `KAYA_FS_REMOVE` → `ramfs_remove(0, path)` | Dosya, alt dosya, boş dizin silindi (`gone=1`); dolu dizin ve olmayan hedef `rc<0`; `/` kullanıcı tarafında engellendi (çekirdeğe çağrı gitmedi) |
| `cat` / `cd` / `cd ..` / `pwd` / `ls` uyumu | Mevcut komutlar tam yol ile yeni dosya/dizinlerde çalışır | Alt dizinde `touch`/`write`, `cd ..`, silme sonrası `ls` başarılı |
| `help` / `version` | Yeni komutlar ve "M8: RAMFS yazma destekli" metni | `help` çıktısı ≥12 satır, `rc=0` |
| RAMFS kalıcılığı | Aynı oturumda uygulama kapanıp yeniden açıldığında dosya durur | `kalici.txt` yazıldı, kterm kapatılıp yeniden açıldı, `cat kalici.txt` başarılı, sonra silindi |

### Yeni ABI özeti (kaynakta doğrulandı)

- `include/kaya/libkaya.h`: `KAYA_FS_MKDIR 408u`, `KAYA_FS_REMOVE 409u`,
  `kaya_mkdir`, `kaya_remove` bildirimleri.
- `userspace/libkaya/libkaya.c`: tek alanlı `{ const char *path; }` mesajıyla
  `KAYA_HANDLE_RAMFS` çağrısı.
- `src/kernel/syscalls.c`: `FS_ACT_MKDIR 408`, `FS_ACT_REMOVE 409`,
  `sys_fs_mkdir` / `sys_fs_remove`; boş yol `-1`, başarıda `0`, hatada negatif
  RAMFS kodu döner. Yollar `kterm` tarafında `resolve_path` ile mutlak ve
  normalize edilir (çekirdekte cwd `0` = kök kabul edilir).

## 3. Test sonuçları (kanıt)

Yeni test: `logs/kterm_write_test.py` — **PASS**, tüm kontroller OK
- Açılış/kapanış: 2/2, kod-0 çıkış: 2
- Log sayıları: touch 4, write 4, append 1, mkdir 5, rm 7
- PANIC: 0, Page Fault/CR2: 0
- Seri log: `logs/kterm_write_serial.log` (66 `[KTERM]` satırı, yasak kalıp yok)

Regresyon paketi (`logs/regression/summary.txt`) — hepsi **PASS**:

| Test | Sonuç | Pencere | Kod-0 | PANIC/PF |
|---|---|---|---|---|
| kterm (eski salt-okunur kabul) | PASS | 5/5 | 5 | 0/0 |
| M7 (`M7_RUNS=1`) | PASS | 6/6 | 8 (ayrıca 4 kod -11 kill) | 0/0 |
| M6 | PASS | 9/9 | 9 | 0/0 |
| M5 | PASS | 8/8 | 8 | 0/0 |
| M4 | PASS | 12/12 | 12 | 0/0 |
| M3 | PASS | 22/22 | 22 | 0/0 |

Final çıktılar:
- `build/kayaos.iso` (23.781.376 B) — sha256 `fff6ac23f2bbf255177016cb1d68b6115fe135598e3cde0ebee5ec1e0fe776ad`
- `assets/kterm.kapp` (20.708 B) — sha256 `80e1d39749b51e641f690273593976046b43715a34303c7f5ab2220755abc132`

## 4. Kısmi / sınırlı yönler

- Test, içerik doğruluğunu **boyut logları** (`size=7/12/10`), `cat` başarılı
  çıktısı ve yeniden açılışta `cat` ile doğrular; dosya baytlarını bire bir
  ekran metniyle karşılaştıran bir içerik testi yoktur. `write`'ın boşluklu
  metni kabul ettiği 10 baytlık boyutla dolaylı doğrulanmıştır.
- `rm` yalnızca dosya ve **boş** dizin siler; dolu dizin reddedilir.
- Dosya başına `RAMFS_FILE_CAPACITY` sınırı geçerli; aşımda yazma `-1` döner.
- Kalıcılık yalnızca aynı QEMU oturumu içindedir; yeniden başlatmada RAMFS
  içeriği kaybolur (tasarım gereği, disk entegrasyonu kapsam dışı).
- `kterm` hâlâ `runapp /kterm.kapp` ile açılan deneme uygulamasıdır; dock
  entegrasyonu yapılmadı, builtin `kterm.c` korunuyor.

## 5. Planlanan / kapsam dışı

- kterm için dock entegrasyonu ve terminalin `.kapp` altyapısına tam taşınması
- Gerçek disk kalıcılığı (AHCI/FAT32) — kapsam dışı
- `mv`, `cp`, özyinelemeli `rm -r`, izin/kullanıcı kavramı
- Diğer uygulamaların (ayarlar, tarayıcı, Doom) `.kapp`'e taşınması
- Ses, ağ, `.op`, `runelf` ve çekirdek terminalindeki `reboot/halt`

## 6. Geri dönüş

Ayrıntı ve komutlar: `RESTORE.txt`. Değişiklik öncesi dosyalar bu klasörde,
değişiklik sonrası referans kopyalar `final/` altında.
