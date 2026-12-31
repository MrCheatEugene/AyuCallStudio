# Студия звонков для AyuGram

Плагин для Windows x64. В AyuGram открой настройки плагинов и выбери
«Студия звонков».

- Саундпад: четыре слота под WAV, кнопки воспроизведения и остановки, общая
  громкость. Поддерживаются файлы PCM 16 бит, моно и стерео, до двух минут.
- Войс-ченджер: радио, робот, повышение и понижение тона, отключение эффекта.
- Звук саундпада смешивается с микрофоном после эффекта. Для воспроизведения
  микрофон должен передавать кадры. Обработка шума в клиенте или на стороне
  собеседника может ослабить отдельные звуки.
- Настройки и пути к WAV сохраняются в AyuCallStudio.ini рядом с DLL.

## Совместимость и установка

Нужна сборка AyuGram для Windows x64 с методами WebRTC
`pluginRecordingSampleRate`, `pluginRecordingChannels`, `pluginRecordedPcm`
и `pluginReplaceRecordedPcm`. Плагин обрабатывает кадры PCM 16 бит по 10 мс
при 48 кГц, моно или стерео. Видеопоток не используется.

Закрой AyuGram, скопируй `vs/MinSizeRel/AyuCallStudio.dll` в папку `plugins`
рядом с `AyuGram.exe` и запусти клиент. При обновлении оставь
`AyuCallStudio.ini` на месте.

## Сборка

Нужны Visual Studio 2022 x64, CMake и Python 3.10 или новее. Скрипт берёт
пути к заголовкам и статическим библиотекам Qt из проекта
`../tdesktop/out/Telegram/Telegram.vcxproj`. Для линковки нужна библиотека
импорта `../tdesktop/out/Telegram/MinSizeRel/AyuGram.lib` от той же сборки.
После изменения ABI движка повтори подготовку и сборку плагина.

```powershell
python -B tools/prepare.py
cmake -S . -B vs -G "Visual Studio 17 2022" -A x64
cmake --build vs --config MinSizeRel --target AyuCallStudio
```

## Проверка

```powershell
cmake -S . -B vs-smoke -G "Visual Studio 17 2022" -A x64 -DAYU_STUDIO_SMOKE=ON
cmake --build vs-smoke --config MinSizeRel --target AyuCallStudio
python -B tools/verify.py
```

Тест запускает `../tdesktop/out/MinSizeRel/AyuGram.exe` с временным рабочим
каталогом. Он проверяет наличие импортируемых функций и создание штатных
элементов настроек в клиенте. Для проверки эффектов, микширования и остановки
звука тест подаёт синтетические кадры через имитацию аудиоустройства.
