# WiFi Extender - ESP32-C6 (Seeed XIAO ESP32C6)

Firmware ESP-IDF untuk mengubah XIAO ESP32C6 menjadi **WiFi range extender/repeater**
yang pengaturannya (nama & password WiFi rumah, nama & password WiFi extender baru)
bisa diatur langsung dari HP lewat browser, tanpa install aplikasi apa pun.

## Cara kerja singkat

- Perangkat memancarkan WiFi-nya sendiri (Access Point) sekaligus tersambung ke
  WiFi rumah kamu (Station) - keduanya jalan bersamaan (mode APSTA).
- Traffic dari WiFi extender diteruskan (NAT/NAPT) ke WiFi rumah, jadi perangkat
  yang connect ke extender-nya dapat internet sungguhan, seperti extender WiFi
  pada umumnya.
- **Pertama kali dinyalakan** (belum ada pengaturan tersimpan): perangkat membuka
  WiFi terbuka bernama `ESP32-Extender-Setup-XXXX` (XXXX = 4 digit dari MAC address,
  unik per perangkat). Sambungkan HP ke WiFi ini, dan halaman pengaturan akan
  muncul otomatis (captive portal, seperti WiFi hotel/kafe) - kalau tidak muncul
  otomatis, buka browser dan kunjungi `http://192.168.4.1`.
- Isi nama+password WiFi rumah, dan nama+password WiFi extender baru, lalu simpan.
  Perangkat akan restart dan mulai memancarkan WiFi extender yang baru.
- Setelah itu, buka `http://192.168.4.1` kapan saja (dari HP yang tersambung ke
  jaringan extender) untuk melihat status koneksi, mengubah pengaturan, atau reset.
- **Reset manual**: tahan tombol **BOOT** di board selama 3 detik saat menyalakan
  perangkat (colokkan kabel sambil menahan BOOT, atau tekan BOOT lalu RESET) untuk
  menghapus semua pengaturan dan kembali ke mode setup awal.

## Penting: antena XIAO ESP32C6

Board XIAO ESP32C6 (rakitan) punya dua pilihan antena yang dipilih lewat RF switch:
antena keramik bawaan (onboard) dan konektor u.FL untuk antena eksternal.
Firmware ini **secara eksplisit mengatur software untuk selalu memakai antena
bawaan (internal)** di awal `app_main()`, lewat `GPIO3` (aktifkan RF switch) dan
`GPIO14` (LOW = antena internal, HIGH = antena eksternal) - lihat `main/antenna.c`.
Kalau kamu memasang antena eksternal U.FL dan ingin memakainya, tinggal ubah
`gpio_set_level(XIAO_C6_RF_SWITCH_SELECT_GPIO, 0)` menjadi `1` di file tersebut.

Sumber: [Seeed Studio Wiki - Getting Started with XIAO ESP32C6](https://wiki.seeedstudio.com/xiao_esp32c6_getting_started/)
(bagian "RF Switch").

## Struktur proyek

```
wifi_extender/
├── CMakeLists.txt              # root project CMake
├── sdkconfig.defaults          # target esp32c6 + NAPT/IP-forward diaktifkan
├── components/
│   └── dns_server/             # DNS hijack server (dari contoh resmi ESP-IDF)
└── main/
    ├── main.c                  # orkestrasi: boot, mode setup vs router, tombol reset
    ├── antenna.c/.h             # pilih antena internal XIAO ESP32C6
    ├── nvs_config.c/.h          # simpan/baca pengaturan WiFi di NVS (flash)
    ├── wifi_extender.c/.h       # AP+STA, auto-reconnect, NAPT/NAT routing
    ├── web_server.c/.h          # server HTTP + API (/status, /scan, /save, /reset)
    └── index.html               # halaman web (form setup + dashboard), Bahasa Indonesia
```

Kode diadaptasi dari dua contoh resmi Espressif ESP-IDF:
- [`examples/wifi/softap_sta`](https://github.com/espressif/esp-idf/tree/master/examples/wifi/softap_sta) -
  pola AP+STA dengan NAPT sebagai WiFi NAT router.
- [`examples/protocols/http_server/captive_portal`](https://github.com/espressif/esp-idf/tree/master/examples/protocols/http_server/captive_portal) -
  pola DNS hijack + HTTP server untuk captive portal.

## Yang perlu disiapkan

- **ESP-IDF v5.3+** (v5.5 direkomendasikan untuk dukungan penuh ESP32-C6/NAPT terbaru).
  Panduan instalasi resmi: <https://docs.espressif.com/projects/esp-idf/en/stable/esp32c6/get-started/>
- Board **Seeed Studio XIAO ESP32C6** + kabel USB-C data (bukan cuma charging).
- `idf.py` sudah bisa dipanggil dari terminal (`. $HOME/esp/esp-idf/export.sh` atau
  `%userprofile%\esp\esp-idf\export.bat` di Windows).

## Build & flash

```bash
cd wifi_extender
idf.py set-target esp32c6
idf.py build
idf.py -p <PORT_SERIAL_KAMU> flash monitor
```

Ganti `<PORT_SERIAL_KAMU>` dengan port serial XIAO (mis. `/dev/ttyACM0` di Linux/Mac,
atau `COM5` dst di Windows - Device Manager akan menampilkan port-nya saat XIAO
dicolok).

Tekan `Ctrl-]` untuk keluar dari serial monitor.

## Pemakaian dari HP (langkah demi langkah)

1. Nyalakan perangkat. Lihat log serial monitor untuk nama WiFi setup persis,
   contoh: `Extender network up. SSID:'ESP32-Extender-Setup-A1B2' password:''`.
2. Di HP, buka pengaturan WiFi, sambungkan ke `ESP32-Extender-Setup-XXXX` (tanpa
   password).
3. Notifikasi "Sign in to network" / "Masuk ke jaringan Wi-Fi ini" biasanya muncul
   otomatis - ketuk itu. Kalau tidak muncul, buka browser apa saja dan kunjungi
   `http://192.168.4.1`.
4. Isi:
   - **WiFi rumah**: nama & password WiFi yang mau diperkuat sinyalnya (bisa pakai
     tombol "Cari WiFi terdekat" untuk memilih dari daftar).
   - **WiFi extender**: nama & password WiFi baru yang akan dipancarkan XIAO.
   - Ketuk **Simpan & Restart**.
5. Tunggu ~10-15 detik, lalu sambungkan HP ke WiFi extender yang baru saja dibuat.
   Dari situ kamu bisa buka `http://192.168.4.1` kapan saja untuk cek status,
   ganti pengaturan, atau reset.

## Konfigurasi lanjutan (opsional, di `sdkconfig.defaults`)

- `CONFIG_LWIP_NAT_PORT_MAP_TABLE_SIZE` - jumlah maksimum koneksi NAT bersamaan
  (default 64, naikkan kalau banyak perangkat/aplikasi yang connect sekaligus).
- Channel WiFi AP saat ini tetap di channel 1 (`main/wifi_extender.c`, fungsi
  `start_ap`) - bisa diubah kalau channel 1 penuh di lingkungan kamu.

## Catatan teknis

- STA akan otomatis mencoba menyambung ulang ke WiFi rumah setiap 3 detik kalau
  terputus (lihat `wifi_extender.c`), jadi extender akan pulih sendiri kalau
  router utama sempat mati/restart.
- DNS hijack (captive portal) **hanya aktif saat mode setup** (belum
  dikonfigurasi). Setelah dikonfigurasi, DNS asli dari router rumah diteruskan
  ke perangkat yang connect ke extender (lewat `esp_netif_set_dns_info`),
  seperti pada contoh resmi `softap_sta`.
- Password kosong = WiFi terbuka (tanpa password); kalau diisi, minimal 8 karakter
  (standar WPA2).
