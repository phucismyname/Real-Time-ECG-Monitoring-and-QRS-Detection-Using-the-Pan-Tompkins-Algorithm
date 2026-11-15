HUONG DAN GHEP VAO DU AN ESP-IDF 5.5.x

1. Copy components/ecg_wifi/ vao thu muc components/ cua project hien tai.
2. Thay main/main.c bang file main/main.c trong goi nay.
3. Sua main/CMakeLists.txt nhu file trong goi nay.
4. GIU NGUYEN cac file web/index.html, web/style.css, web/app.js HIEN CO cua ban
   trong thu muc main/web/. (Goi nay KHONG kem cac file web vi ban chua gui.)
5. idf.py reconfigure build flash monitor

File thu vien: components/ecg_wifi/include/ecg_wifi.h
Ham goi: ecg_wifi_start();

Luu y: Du lieu ECG/BPM/RR/RPM van la du lieu gia lap.
SSID: ESP32S3_ECG, password: 12345678; http://192.168.4.1
Thu vien nay giu nguyen cach nhung web assets trong main/CMakeLists.txt
va cac linker symbol _binary_index_html_start... nhu file goc.
Neu project ban da dang nhung web theo mot cach khac, phai giu dung
ten symbol nhung hien co.
