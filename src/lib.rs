#![no_std]
#![no_main]
#![feature(abi_x86_interrupt)]
#![feature(alloc_error_handler)]

extern crate alloc;

mod allocator;
mod ata;
mod ramdisk;
mod auth;
mod autostart;
mod bootlogo;
mod bootprof;
mod bootchain;
mod bootmap;
mod bugreport;
mod cli;
mod cloudauth;
mod cp866;
mod cpuid;
mod crypto;
mod crypto_storage;
mod devauth;
mod devmode;
mod diag;
mod dinit;
mod ds;
mod duil;
mod erofs;
mod erofs_disk;
mod ext2;
mod font;
mod font_cyrillic;
mod font_full;
mod gpu;
mod hal;
mod hda;
mod drivers;
mod init_parser;
mod install;
mod interrupts;
mod jpeg;
mod keyboard;
mod ps2_set2;
mod lang;
mod linux;
mod loginui;
mod luks;
mod media;
mod mediapack;
mod mex;
mod nanocore;
mod mm;
mod module;
mod mouse;
mod mouse_speed;
mod mouse_buttons;
mod usb_hid_mouse;
mod usb_keyboard;
mod usb2;
mod microcode;
mod net;
mod nouveau;
mod nvidia_probe;
mod partition_map;
mod pci;
mod pkg;
mod png;
mod port;
mod process;
mod process_ipc;
mod service_rpc;
mod process_heartbeat;
mod session_snapshot;
mod boot_config;
mod renderer;
mod rng;
mod rtc;
mod rtl8139;
mod sched;
mod security_monitor;
mod serial;
mod sound;
mod spinlock;
mod sync;
mod sysfs;
mod timer;
mod ui;
mod update;
mod userfs;
mod usermode;
mod vault;
mod vbe;
mod vga;
mod vgaglobal;
mod vfs;
mod vmmouse;

use core::panic::PanicInfo;

/// Версия ядра. Единственный источник — остальные места берут её отсюда,
/// чтобы в отчёте об отказе и в `about` не расходились версии.
pub const KERNEL_VERSION: &str = "0.3.0-beta";

/// Полная строка релиза: имя + версия + архитектура.
pub const OS_RELEASE: &str = "DeiX 0.3.0-beta x86_64";

/// Идентификатор сборки: архитектура и режим компиляции.
pub const BUILD_ID: &str = "x86_64-unknown-deix (no_std, release)";

#[panic_handler]
fn panic(info: &PanicInfo) -> ! {
    // Отказ ядра обрабатывает система диагностики: она регистрирует событие
    // в кольцевом буфере, собирает отчёт в статический буфер (куча может быть
    // тем, что повреждено), пишет его сырыми секторами и рисует экран.
    //
    // Паник-хендлер вызывается и в ситуациях, когда diag ещё не готов
    // (отказ до его инициализации), поэтому есть запасной путь в serial.
    crate::diag::panic::rust_panic(info)
}

/// Точка входа, которую вызывает наш ассемблерный загрузчик
/// (long_mode_init.asm) после перехода в 64-битный режим.
#[no_mangle]
pub extern "C" fn kernel_main() -> ! {
    // На этом этапе прерывания ещё физически выключены (interrupts::init()
    // ниже их только включит), поэтому прямой доступ безопасен.

    // ВАЖНО для установленного диска: install не копирует .data ядра
    // (там живое состояние SpinLock/глобалов), поэтому на старте WRITER
    // нулевой — переинициализируем его ДО первого вывода.
    vgaglobal::early_init_writer();

    // Дозагружаем кириллицу в VGA-шрифт до первого вывода на экран —
    // делаем это раньше clear_screen, чтобы не мигать штатным шрифтом.
    serial::init();
    crate::serial_println!("=== DeiX boot: serial debug active ===");

    crate::serial_println!("[deix] A: font start");
    if !vbe::using_bios_framebuffer() { font::install_cyrillic_font(); }
    crate::serial_println!("[deix] B: font done");

    if !vbe::using_bios_framebuffer() {
        vgaglobal::with_writer(|w| w.clear_screen());
        bootlogo::show_early_text();
    }
    vgaglobal::set_boot_quiet(true);
    crate::serial_println!("[deix] C: clear done");

    println!("{} - mini kernel booted successfully!", OS_RELEASE);
    crate::serial_println!("[deix] D: println done");
    println!("Long mode: OK | Paging: OK | VGA text driver: OK");
    crate::serial_println!("[deix] E: long mode println");
    println!("Cyrillic VGA font: OK (loaded into plane 2)");
    crate::serial_println!("[deix] F: cyrillic println");

    // IDT СТАВИТСЯ ПЕРВОЙ — до любой другой работы.
    //
    // Раньше она инициализировалась после ramdisk и microcode, и всё
    // это время таблица прерываний была пустой. На реальном железе
    // (ноутбук ASUS, Sandy Bridge) машина уходила в TRIPLE FAULT сразу
    // после вывода строки про шрифт: чипсет присылает NMI, SMI или
    // Machine Check, вектора для них нет — процессор перезагружается.
    // В QEMU этих источников прерываний просто не существует, поэтому
    // дефект не воспроизводился ни в одном прогоне.
    println!("Boot step 1/4: interrupts");
    interrupts::init();

    // ATA-проверка RAM-диска может формировать сообщение об ошибке через alloc.
    allocator::init();

    // RAM-диск: загрузчик (ramboot/ISO-стаб) положил весь образ в
    // 0x4000000. Если аппаратный ATA-диск отвечает и содержит тот же
    // образ — работаем через ATA (данные сохраняются); если нет
    // (USB/Ventoy) — разделы читаются из памяти. Чтение защищено
    // обработчиками исключений.
    println!("Boot step 2/4: ramdisk");
    crate::ramdisk::init();

    // Микрокод: ЧТЕНИЕ версии безопасно, ПРИМЕНЕНИЕ отключено по
    // умолчанию (на реальном железе вызывало перезагрузку).
    println!("Boot step 3/4: microcode");
    crate::microcode::init();
    println!("IDT + PIC 8259: OK");
    crate::serial_println!("[deix] G: idt ok");

    println!("Boot step 4/4: timer + heap");
    timer::init();
    println!("PIT timer (~100 Hz): OK");
    crate::serial_println!("[deix] H: pit ok");

    println!("Heap allocator (16 MiB): OK");
    crate::serial_println!("[deix] I: heap ok");
    bootprof::mark("heap ready");

    // Система диагностики: с этого момента каждое существенное событие
    // регистрируется в кольцевом буфере и уходит в serial. Постоянное
    // хранилище подключается позже (diag::storage_ready), когда /userdata
    // доступен — буфер до тех пор ничего не теряет.
    diag::init();
    bootprof::mark("diag ring ready");

    // Mouse/controller commands and their ACKs share port 0x60 with IRQs.
    // Prevent an IRQ handler from stealing a response during configuration.
    sync::without_interrupts(|| mouse::init(800, 600));
    let keyboard_ok = keyboard::init();
    println!("PS/2 keyboard: {} (IRQ1 + polling)", if keyboard_ok { "initialized" } else { "unconfirmed" });
    println!("PS/2 mouse: initialization attempted");

    if crate::ramdisk::is_active() {
        // Загрузка с USB/Ventoy: разделы читаются из RAM-диска, аппаратный
        // ATA-контроллер к флешке отношения не имеет — инициализацию
        // пропускаем (порты 0x1F0 либо не отвечают, либо ведут себя как
        // чужой диск).
        println!("ATA disk: not used (RAM-диск активен — загрузка с USB/Ventoy)");
    } else if ata::is_present() {
        match ata::enable_multiple() {
            0 => crate::serial_println!("[ata] READ MULTIPLE недоступен — чтение по одному сектору"),
            n => crate::serial_println!("[ata] READ MULTIPLE включён: {} секторов за один DRQ", n),
        }
        ata::enable_irq_wait();
        println!("ATA disk: OK (PIO mode)");
    } else {
        println!("ATA disk: not detected");
    }

    bootprof::mark("ata probe");
    let net_ok = rtl8139::init();
    bootprof::mark("rtl8139 init");
    if net_ok {
        println!(
            "Network: IP {}.{}.{}.{} (type 'ifconfig' for details)",
            net::my_ip()[0], net::my_ip()[1], net::my_ip()[2], net::my_ip()[3]
        );
    } else {
        println!("Network: no RTL8139 card found (run QEMU with '-net nic,model=rtl8139 -net user')");
    }


    let gpu_info = gpu::detect();
    let gpu_ok = gpu_info.is_some();
    bootprof::mark("gpu detect");
    match gpu_info {
        Some(info) => {
            println!(
                "GPU: {} detected (device ID {:#06x}). Type 'gpu info' for details.",
                info.vendor.name(),
                info.device_id
            );
        }
        None => println!("GPU: no display controller found on PCI bus"),
    }

    let audio_ok = hda::init();
    bootprof::mark("hda init");
    if audio_ok {
        println!("Audio: Intel High Definition Audio (HDA) ready");
    } else {
        println!("Audio: PC Speaker (run QEMU with '-device intel-hda -device hda-duplex' for HDA)");
    }

    println!("Default language: English. Type 'lang ru' to switch to Russian.");

    bootlogo::show("starting system...");
    bootprof::mark("boot logo shown");

    bootlogo::set_status("verifying boot partitions...");
    match crate::bootchain::run_boot_chain() {
        Ok(summary) => crate::println!("{}", summary),
        Err(e) => {
            crate::println!("  [bootchain] Предупреждение: {}", e);
        }
    }

    bootprof::mark("bootchain done");
    bootlogo::set_status("initializing memory...");
    // Инициализируем менеджер памяти (физический + виртуальный).
    mm::phys::init();
    println!("  [mm] Physical page allocator: OK");
    mm::print_stats();
    bootprof::mark("mm phys init");

    // Полнодисковое шифрование (XTS-AES-256). ЕДИНЫЙ ПАРОЛЬ: пароль учётной
    // записи пользователя является ключом шифрования диска.
    // При заводской настройке диск не зашифрован; первая настройка
    // (создание первого аккаунта) ВКЛЮЧАЕТ шифрование. При
    // последующих загрузках разблокировка происходит на экране входа.
    match crate::crypto_storage::is_encryption_enabled() {
        true => {
            crate::serial_println!("[crypto] Диск зашифрован (XTS-AES-256) — разблокировка при входе.");
            crate::println!("  [crypto] Диск зашифрован (XTS-AES-256). Разблокировка — паролем аккаунта.");
        }
        false => {
            crate::serial_println!("[crypto] Диск не зашифрован.");
            crate::println!("  [crypto] Хранилище готово.");
        }
    }


    // Загружаем модули ядра (.kmod файлы) с ext2-диска.
    // Модули расширяют функциональность ядра: сеть, графика, криптография.
    // Если модуль не найден на диске — система продолжает работу без него.
    bootprof::mark("crypto state check");
    if update::pending() {
        crate::println!("  [update] an update is waiting: kernel modules are not loaded, /system is about to be replaced.");
    } else {
        module::load_boot_modules();
    }
    bootprof::mark("kmod load");

    // Snapshot the on-disk configuration before task scheduling. The kernel
    // exposes bytes to authorized processes; it does not parse them here.
    if !boot_config::init() {
        crate::serial_println!("[boot-config] /system/etc/init.deix unavailable or too large");
    }
    // Optional until the private Dinit migration is complete. A missing
    // manifest remains unavailable rather than silently fabricating policy.
    let _ = boot_config::init_manifest();

    // GDT/TSS ставим ПЕРВЫМИ: планировщик кладёт в начальный кадр задачи
    // SS=0x10 (kernel data), а в GDT загрузчика есть только null и
    // kernel code — без полной GDT первое же переключение даёт #GP.
    usermode::init();

    // ПЛАНИРОВЩИК: включаем вытесняющую многозадачность.
    sched::start();
    if !service_rpc::start_worker() {
        crate::serial_println!("[service-rpc] worker unavailable; service requests will fail");
    }
    if option_env!("DEIX_TEST_ADDRESS_SPACE") == Some("1") {
        if crate::vfs::read_file("/system/etc/init.deix")
            .map_or(false, |script| script.as_slice() == crate::init_parser::INIT_DEIX_SCRIPT.as_bytes()) {
            crate::serial_println!("[vm-test] PASS: system init configuration matches fallback");
        } else {
            crate::serial_println!("[vm-test] FAIL: system init configuration mismatch");
        }
        if sched::address_space_selftest() {
            crate::serial_println!("[vm-test] PASS: private CR3 switched between tasks");
        } else {
            crate::serial_println!("[vm-test] FAIL: private CR3 test");
        }
        if sched::ring3_address_space_selftest() {
            crate::serial_println!("[vm-test] PASS: CPL3 private pages and kernel access fault");
        } else {
            crate::serial_println!("[vm-test] FAIL: CPL3 isolation test");
        }
        if sched::private_ipc_selftest() {
            crate::serial_println!("[vm-test] PASS: IPC exchanged between isolated processes");
        } else {
            crate::serial_println!("[vm-test] FAIL: isolated process IPC exchange");
        }
        if sched::managed_service_selftest() {
            crate::serial_println!("[vm-test] PASS: live managed service reconciled without duplication");
        } else {
            crate::serial_println!("[vm-test] FAIL: managed service reconciliation");
        }
        if sched::private_elf_selftest() {
            crate::serial_println!("[vm-test] PASS: system VFS ELF executed in private CPL3");
        } else {
            crate::serial_println!("[vm-test] FAIL: system VFS ELF execution");
        }
        if sched::private_dinit_policy_selftest() {
            crate::serial_println!("[vm-test] PASS: isolated Dinit policy prototype");
        } else {
            crate::serial_println!("[vm-test] FAIL: isolated Dinit policy prototype");
        }
    }
    usb2::host::init();
    bootprof::mark("usermode+sched start");

    // Самопроверки sched/ring3 из загрузки УБРАНЫ: они своё отработали
    // (результаты зафиксированы в REFACTOR_REPORT.md), а kernel.bin
    // упёрся в потолок 572 КиБ — буфер загрузчика на 0x11000 граничит
    // с видеопамятью VGA. Запустить вручную: 'threads test'.

    // DeiX Security Subsystem (Ring 0 / Vault): проверка карты разделов
    // /system (EROFS RO) + /userdata (EXT2 RW) и разбор скрипта init.deix
    // процессом PID 1 (Dinit).
    partition_map::validate_partition_map_report();
    bootprof::mark("partition map validate");
    init_parser::boot_report(init_parser::INIT_DEIX_SCRIPT);
    security_monitor::boot_selfcheck();
    bootprof::mark("init script + security selfcheck");
    crate::dinit::init();
    bootprof::mark("dinit init");
    crate::serial_println!("[deix] Dinit (PID 1, Ring 0) запущен");

    // Nano-Core: нанослой ядра — DAG зависимостей, heartbeat-мониторинг,
    // IPC-шина. Запускается ПОВЕРХ dinit (PID 1 занят); использует задачи
    // ядра (sched) и процесс-менеджер (process) для реальных процессов.
    crate::nanocore::run(crate::nanocore::orchestrator::RunMode::Normal);
    bootprof::mark("nanocore init + boot chain");
    crate::serial_println!("[deix] Nano-Core запущен (dag/heartbeat/ipc)");

    // ВНИМАНИЕ: autostart::run() ПЕРЕНЕСЁН за экран входа (см. ниже).
    // Раньше он выполнялся здесь — до аутентификации, и любой, кто мог
    // записать AUTOSTART.CFG, получал исполнение команд в обход входа
    // (например, строкой "gpu mode 800x600" можно было увести систему
    // в графику и не увидеть логин вовсе). Это дыра в безопасности.

    // Контрольный список загрузки: каждая строка — реальная проверка
    // подсистемы, сбой регистрируется в журнале со своим кодом DX-*.
    diag::boot::screen(net_ok, audio_ok, gpu_ok);
    bootprof::mark("diag boot screen");

    // Если прошлая сессия завершилась отказом ядра (дамп в сырых секторах,
    // LBA 2048), сообщаем об этом до входа. Плановая перезагрузка дампа
    // не оставляет и диалога не вызывает.
    diag::cli::announce_previous_failure();

    bootlogo::set_status("system ready");
    bootprof::mark("system ready, waiting at login");

    // Экран входа — до первого запуска создаёт первый аккаунт, при
    // последующих запусках требует ввод логина/пароля (сверяется с
    // солёным SHA-256 хэшем, хранящимся на ext2 — см. auth.rs). Реальный
    // пароль нигде не сохраняется на диске в открытом виде.
    // Графический вход сменяет лого (рисуют в один framebuffer).
    if !vbe::using_bios_framebuffer() { vgaglobal::set_boot_quiet(false); }
    if !renderer::has_active_framebuffer() {
        vgaglobal::with_writer(|w| w.clear_screen());
    }
    let username = match loginui::run() {
        Some(name) => {
            // ОБЯЗАТЕЛЬНО возвращаем текстовый режим: иначе графика
            // остаётся на мониторе, а CLI пишет в невидимый буфер —
            // это и выглядело как "картинка не пропадает".
            if !vbe::using_bios_framebuffer() { loginui::back_to_text(); }
            crate::println!("Welcome to DeiX, {}!", name);
            name
        }
        None => auth::run_login_screen(),
    };
    bootprof::mark("login finished (includes the time the user spent typing)");
    bootchain::finish();
    update::run_apply_mode();
    cli::set_current_user(&username);
    let uid = if username == "root" { 0 } else { 1000 };
    if !session_snapshot::publish_authenticated(uid, &username, timer::uptime_ms()) {
        crate::serial_println!("[session] authenticated login cannot be represented in private ABI");
    }
    if option_env!("DEIX_TEST_ADDRESS_SPACE") == Some("1") {
        if sched::session_snapshot_selftest(uid, &username) {
            crate::serial_println!("[vm-test] PASS: authenticated session snapshot");
        } else {
            crate::serial_println!("[vm-test] FAIL: authenticated session snapshot");
        }
    }
    if let Some(dinit) = crate::dinit::DINIT.lock().as_mut() {
        dinit.register_user(uid, &username);
    }

    // Все записи первого входа (профиль, журналы, каталоги, autostart) идут
    // одним пакетом: кеш диска сбрасывается один раз в конце, а не после
    // каждой мелкой операции (каждый сброс — fsync образа на хосте).
    let first_login_writes = ata::FlushBatch::begin();

    // Профиль пользователя: /userdata/home/<имя>/{files,configs}.
    if let Err(e) = userfs::init_profile(&username) {
        crate::println!("  [userfs] профиль не создан: {}", e.message());
    }

    // /userdata доступен (и расшифрован, если включено шифрование) —
    // подключаем постоянные журналы и сбрасываем в них всё, что накопил
    // кольцевой буфер с начала загрузки. События до этой точки не теряются.
    bootprof::mark("user profile init");
    diag::storage_ready();
    bootprof::mark("diag storage_ready");
    crate::serial_println!("[deix] J: storage_ready done ({} ms)", timer::uptime_ms());

    // Канонический layout /userdata: недостающие каталоги создаются
    // идемпотентно (mkdir_p) при каждом входе.
    for d in [
        "/userdata/home", "/userdata/config", "/userdata/apps", "/userdata/packages",
        "/userdata/downloads", "/userdata/cache", "/userdata/update", "/userdata/log",
    ] {
        let _ = vfs::mkdir(d);
    }

    // Базовый /userdata/config/autostart.cfg — создаём при первом входе.
    autostart::ensure_default();
    bootprof::mark("userdata dirs + autostart defaults");
    drop(first_login_writes);
    bootprof::mark("first login writes flushed");
    crate::serial_println!("[deix] K: autostart ensure_default done ({} ms)", timer::uptime_ms());

    // Автозапуск ТОЛЬКО после успешного входа: команды выполняются от
    // имени вошедшего пользователя, а не анонимно до аутентификации.
    autostart::run();
    bootprof::mark("autostart run");
    crate::serial_println!("[deix] L: autostart run done ({} ms)", timer::uptime_ms());

    // UI-звуки (PC speaker, src/sound.rs; файлы *.dps в /system/media/audio/ui —
    // если в образе их нет, просто играем в тишине, как раньше).
    // Загрузка шла с USB-флешки (RAM-диск) — сигнал «носитель подключён»,
    // затем общий стартовый сигнал «система готова». Играет отдельная
    // задача: звук идёт секунды, и ждать его до приглашения незачем.
    if sched::spawn("boot-sound", boot_sound_task).is_none() {
        boot_sound_task();
    }

    bootprof::mark("boot sound + cli prompt");
    if vbe::using_bios_framebuffer() {
        // Firmware mode cannot be changed after leaving BIOS. Keep the
        // active scanout; do not program Bochs/VGA ports on real hardware.
        crate::serial_println!("[desktop] starting BIOS framebuffer desktop");
        loop { ui::run_desktop_session(|_, _| false); }
    }
    cli::run();
}

/// Стартовые UI-звуки; выполняется в фоновой задаче планировщика.
extern "C" fn boot_sound_task() {
    if crate::ramdisk::is_active() {
        let _ = sound::play_ui(sound::UiSound::UsbConnect);
    }
    let _ = sound::play_ui(sound::UiSound::Startup);
    let _ = sound::play_ui(sound::UiSound::Welcome);
    crate::serial_println!("[deix] M: startup sound done ({} ms)", timer::uptime_ms());
}

/// Полный сброс глобальных структур состояния (.data/.bss) перед переносом
/// ядра на установленный диск (команда `install`). Предотвращает перенос
/// живых указателей на кучу и мусорных дескрипторов сессии.
pub fn reset_all_globals() {
    crate::cli::set_current_user("");
    crate::cli::set_cwd("");
    let _ = crate::vgaglobal::end_capture();
    crate::vgaglobal::early_init_writer();
    crate::module::reset_loaded_modules();
    crate::renderer::reset_renderer();
    crate::diag::ring::clear();
    crate::diag::panic::clear_previous_failure();
    crate::crypto_storage::lock();
    crate::linux::syscall::reset_stats();
    *crate::dinit::DINIT.lock() = None;
}
