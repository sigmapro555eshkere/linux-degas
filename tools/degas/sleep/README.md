# Сон Xiaomi 14T с деревом LK

Для MT6897 нужны две независимые части. Модуль `degas-lpm` передаёт
MCUPM показания архитектурного счётчика и время Linux. Служба
`degas-cpuidle` после проверки готовности включает состояния PSCI
`cpuoff`, `clusteroff` и `mcusysoff`. Политика по умолчанию в
`cpuidle-psci.c` сохраняет WFI на случай сбоя.

Вторую часть, системный сон, даёт `CONFIG_SUSPEND`. В режиме `s2idle`
ядро замораживает процессы, приостанавливает устройства и использует
доступные уровни простоя CPU. ATF на проверенном телефоне сообщает
PSCI 1.1 без OSI и SYSTEM_SUSPEND. Linux не предлагает `deep` (S3).
Запрос `mcusysoff` в статистике отдельного CPU сам по себе не
подтверждает отключение питания всего кластера, памяти или SoC.

## Что проверяет драйвер

На проверенном образе ATF по 0x48814b0c и 0x4882c330 переход CPU PM
зависит от состояния канала 3 MCUPM. RV33_A ждёт версию времени
в канале 4. Порядок записи сверялся с модулем Xiaomi и реализацией
[MediaTek mcupm_timesync.c](https://github.com/mt6897-devs/android_kernel_device_modules_6.1/blob/e97eae2024ea54468ab065906a78db88cf71a0b1/drivers/misc/mediatek/mcupm/v2/mcupm_timesync.c).
Драйвер проверяет маркеры платы и диапазоны из LK. В канале 4 он
пишет только четыре слова в порядке 12, 13, 15, 14. Состояние MCDI
и подтверждение готовности 0xa5a55a5a читает из канала 3.
Проверенные прошивки приведены в журнале проекта за 14 декабря 2026 г.
Для другой версии прошивки сначала сверить размещение каналов.

Таймер запускает службу через 42 секунды после старта ядра. ATF
сверяет CNTPCT с 520000001 (40 секунд при 13 МГц). Задержка от
загрузки Linux учитывает быстрый выбор LINUX в меню UEFI.
Служба привязывает пробу к CPU3. После короткого запроса CPU off она
загружает модуль, ждёт `mcdi_ready` и проверяет рост `usage`.
Остановка возвращает CPU0–7 в WFI. Системные уровни 4–8 остаются
запрещены. В частности, `state8` из LK зарезервирован для отдельного
согласования сна с прошивкой.

## Сборка

Из дерева Linux передайте в `K` абсолютный путь к отдельному каталогу
сборки, в `BASE` путь к конфигурации работающего ядра Fedora для degas.
Для проверки нужен отдельный LOCALVERSION, поскольку PM_SLEEP меняет
структуры ядра и модулей.

```sh
export ARCH=arm64 LLVM=1 LOCALVERSION=-waydroid-sleep
mkdir -p "$K"
scripts/kconfig/merge_config.sh -m -O "$K" "$BASE" tools/degas/sleep/sleep.config
make O="$K" olddefconfig
make O="$K" -j14 Image modules
make O="$K" M="$PWD/tools/degas/sleep" MO="$K/lpm" W=1 modules
```

Сверить `scripts/diffconfig`, наличие FT3683, MT6363 и всех модулей
Fedora. Пересобрать внешние модули для того же ABI. До смены boot
разместить полный комплект в отдельном каталоге релиза. Установить
`degas-cpuidle` и `degas-suspend` с правами 0755 в `/usr/local/libexec/degas-sleep`,
а `degas-cpuidle.service` и `degas-cpuidle.timer` в `/etc/systemd/system`.
Положить `50-degas.conf` в `/etc/systemd/system/systemd-suspend.service.d/`.
В подкаталог
`/usr/local/libexec/degas-sleep/<kernel.release>/` скопировать
`degas-lpm.ko` и `config.sha256` с одним SHA-256 файла .config.
При несовпадении хеша с распакованным /proc/config.gz служба прекращает
запуск до загрузки модуля. После `systemctl daemon-reload` выполнить
`systemctl enable --now degas-cpuidle.timer`. Для возврата к WFI
выполнить `systemctl disable --now degas-cpuidle.timer`, затем
`systemctl stop degas-cpuidle.service`.

Не использовать прежний conninfra.ko. В драйвере MT6897 проверка
разницы UTC использует ktime_get_boottime() вместо прямого доступа
к системному счётчику VLPSYS. В старом модуле при разморозке задач
чтение счётчика приводило к SError и перезапуску.

## Пробуждение

Запускать сон через `systemctl suspend`. Прямая запись в
`/sys/power/state` обходит подготовку устройств. В текущей конфигурации
PMIF нет IRQ кнопки. Обычный опрос input замораживается. У всех
состояний PSCI из DT есть enter_s2idle, при этом ядро останавливает
локальный тик. Для пробуждения systemd временно оставляет CPU0 в WFI.
На нём драйвер читает MT6363 TOPSTATUS каждые 75 мс. CPU1–7 могут
входить в mcusysoff. Удерживаемая кнопка игнорируется до отпускания.
Сбой чтения вызывает выход из сна. Опрос требует энергии. Для перехода
всех восьми CPU в mcusysoff во время сна нужен аппаратный источник
пробуждения от кнопки.

С активным USB gadget контроллер MTU3 возвращает -EBUSY. Обработчик
отвязывает UDC, ждёт секунду для завершения сетевых событий, затем
systemd запускает сон. USB-SSH прерывается. После пробуждения или
ошибки ExecStopPost восстанавливает UDC, адрес USB и прежние состояния
CPU0. На хосте может понадобиться повторная активация сетевого профиля.
Модем и Wi-Fi сохраняют возможность досрочного пробуждения.

Для теста можно записать таймаут в миллисекундах в
`/sys/module/degas_mt6363_powerkey/parameters/test_wake_ms`.
После проверки вернуть ноль. Сверить boot ID, дельты
`/sys/devices/system/cpu/cpu*/cpuidle/state3/s2idle/{usage,time}`,
`/sys/power/suspend_stats`, `/sys/power/pm_wakeup_irq` и журнал ядра.
Запись `power key wake` указывает на кнопку, `s2idle test timeout` на
таймер. Обычный счётчик usage и наличие suspend exit недостаточны,
поскольку устройство может сразу выйти из сна по сетевому IRQ.
Хост-тест обработчика — `python3 -B tools/degas/sleep/test_suspend.py`.
