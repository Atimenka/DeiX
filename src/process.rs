//! Менеджер процессов — единая точка учёта всего, что исполняется.
//!
//! До этого модуля «процесс» существовал в трёх несвязанных местах:
//! Dinit выдавал службам номера из собственного счётчика, планировщик
//! держал задачи в своей таблице, а загрузчики ELF/MEX вообще не знали
//! ни о каких PID. Здесь они сводятся в одну структуру:
//!
//! ```text
//! Process
//!  ├── PID / UID / parent
//!  ├── FD table + cwd
//!  ├── capabilities
//!  └── sched slot  → планировщик
//! ```
//!
//! Dinit создаёт процесс через [`spawn`], MEX-загрузчик размещает образ
//! в фиксированной области MEX, планировщик получает задачу,
//! привязанную к PID через `sched::spawn_pid`; сам пользовательский код
//! исполняется в Ring 3 через `mex::run_ring3`. Обратный путь —
//! [`notify_exit`]: завершение задачи помечает процесс завершённым, и
//! Dinit может применить свою политику перезапуска.
//!
//! Static PIE ELF processes use private page tables and a dedicated CPL3
//! scheduler frame. Their syscall interface is still intentionally restricted.

use alloc::format;
use alloc::string::String;
use alloc::vec::Vec;

use crate::spinlock::{SpinLock, IrqSpinLock};

/// Максимум одновременно живых процессов.
const MAX_PROCS: usize = 32;
/// Максимум открытых дескрипторов на процесс.
const MAX_FDS: usize = 16;

// ==================== Состояния и возможности ====================

/// Состояние процесса.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub enum ProcessState {
    /// Слот свободен.
    Empty,
    /// Создан, образ ещё не размещён.
    Created,
    /// Исполняется (задача есть в планировщике).
    Running,
    /// Завершён и ещё не пожнат родителем.
    Zombie,
    /// Завершён и освобождён.
    Reaped,
}

impl ProcessState {
    pub fn as_str(self) -> &'static str {
        match self {
            ProcessState::Empty => "empty",
            ProcessState::Created => "created",
            ProcessState::Running => "running",
            ProcessState::Zombie => "zombie",
            ProcessState::Reaped => "reaped",
        }
    }

    /// Занимает ли процесс слот таблицы.
    pub fn occupies_slot(self) -> bool {
        matches!(self, ProcessState::Created | ProcessState::Running)
    }
}

/// Биты возможностей процесса. Проверка прав на файл, сеть и запуск
/// служб идёт через них, а не через сравнение имени пользователя.
pub mod cap {
    /// Чтение произвольных путей.
    pub const READ_ANY: u64 = 1 << 0;
    /// Запись в /userdata.
    pub const WRITE_USERDATA: u64 = 1 << 1;
    /// Доступ к сети.
    pub const NETWORK: u64 = 1 << 2;
    /// Доступ к аудиоустройствам.
    pub const AUDIO: u64 = 1 << 3;
    /// Доступ к кадрам дисплея.
    pub const GRAPHICS: u64 = 1 << 4;
    /// Запуск и остановка служб через Dinit.
    pub const MANAGE_SERVICES: u64 = 1 << 5;
    /// Установка пакетов.
    pub const INSTALL: u64 = 1 << 6;
    /// Отправка сообщений другим процессам с включённым приёмом.
    pub const IPC_SEND: u64 = 1 << 7;
    /// Приём адресованных этому процессу сообщений.
    pub const IPC_RECEIVE: u64 = 1 << 8;
    /// Read the bounded boot-time /system/etc/init.deix snapshot.
    pub const READ_BOOT_CONFIG: u64 = 1 << 9;
    /// Send authenticated liveness heartbeats for this process only.
    pub const HEARTBEAT: u64 = 1 << 10;
    /// Permission to grant a bounded subset of the caller's own rights.
    pub const DELEGATE_SERVICES: u64 = 1 << 11;
    /// Submit bounded messages to the kernel diagnostic log.
    pub const WRITE_LOG: u64 = 1 << 12;
    /// Read the current authenticated local session identity.
    pub const READ_SESSION: u64 = 1 << 13;
    /// Only capabilities with implemented isolated-process interfaces are
    /// currently delegable. Supervisor/installer authority is never delegated.
    pub const DELEGABLE: u64 = IPC_SEND | IPC_RECEIVE | HEARTBEAT | READ_BOOT_CONFIG | WRITE_LOG;
    /// Полный набор для системных служб Dinit.
    pub const SYSTEM: u64 = READ_ANY
        | WRITE_USERDATA
        | NETWORK
        | AUDIO
        | GRAPHICS
        | MANAGE_SERVICES
        | INSTALL;
}

// ==================== Файловые дескрипторы ====================

/// Открытый дескриптор. Чтение/запись через дескриптор со смещением
/// не реализованы, поэтому дескриптор хранит только путь и режим.
#[derive(Debug, Clone)]
pub struct Fd {
    pub path: String,
    pub read_only: bool,
}

/// Таблица дескрипторов процесса.
#[derive(Debug)]
pub struct FdTable {
    slots: [Option<Fd>; MAX_FDS],
}

impl FdTable {
    const fn new() -> Self {
        const NONE: Option<Fd> = None;
        FdTable { slots: [NONE; MAX_FDS] }
    }

    /// Занимает свободный слот. Возвращает номер дескриптора.
    pub fn alloc(&mut self, fd: Fd) -> Option<usize> {
        for (i, slot) in self.slots.iter_mut().enumerate() {
            if slot.is_none() {
                *slot = Some(fd);
                return Some(i);
            }
        }
        None
    }

    pub fn get(&self, num: usize) -> Option<&Fd> {
        self.slots.get(num).and_then(|s| s.as_ref())
    }

    pub fn close(&mut self, num: usize) -> bool {
        match self.slots.get_mut(num) {
            Some(slot) if slot.is_some() => {
                *slot = None;
                true
            }
            _ => false,
        }
    }

    /// Количество открытых дескрипторов.
    pub fn open_count(&self) -> usize {
        self.slots.iter().filter(|s| s.is_some()).count()
    }
}

// ==================== Процесс ====================

/// Процесс DeiX.
pub struct Process {
    pub pid: u32,
    pub uid: u32,
    pub parent: u32,
    pub name: String,
    pub state: ProcessState,
    pub caps: u64,
    pub cwd: String,
    pub fds: FdTable,
    /// Слот планировщика для основной нити.
    pub sched_id: Option<usize>,
    pub exit_code: Option<i32>,
    pub started_at_ms: u64,
    heartbeat: Option<crate::process_heartbeat::Heartbeat>,
    /// Путь к образу, из которого процесс запущен.
    pub image_path: String,
    /// Stable kernel-assigned service identity, absent for ordinary processes.
    service_identity: Option<String>,
    /// Код последней ошибки процесса (значение `diag::ErrorCode`), 0 — ошибок не было.
    pub last_error_code: u32,
    /// Описание последней ошибки процесса.
    pub last_error: String,
}

impl Process {
    const fn blank(pid: u32) -> Self {
        Process {
            pid,
            uid: 0,
            parent: 0,
            name: String::new(),
            state: ProcessState::Empty,
            caps: 0,
            cwd: String::new(),
            fds: FdTable::new(),
            sched_id: None,
            exit_code: None,
            started_at_ms: 0,
            heartbeat: None,
            image_path: String::new(),
            service_identity: None,
            last_error_code: 0,
            last_error: String::new(),
        }
    }

    /// Разрешает путь относительно `cwd` в абсолютный путь VFS.
    pub fn resolve(&self, path: &str) -> String {
        if path.starts_with('/') {
            return String::from(path);
        }
        if self.cwd.ends_with('/') {
            format!("{}{}", self.cwd, path)
        } else {
            format!("{}/{}", self.cwd, path)
        }
    }
}

// ==================== Таблица процессов ====================

static PROCS: IrqSpinLock<[Process; MAX_PROCS]> = IrqSpinLock::new([const { Process::blank(0) }; MAX_PROCS]);
static NEXT_PID: IrqSpinLock<u32> = IrqSpinLock::new(2);

/// Ошибки менеджера процессов.
#[derive(Debug, Clone, PartialEq, Eq)]
pub enum ProcessError {
    TableFull,
    NotFound(u32),
    AlreadyManaged(u32),
    BadImage(String),
    Vfs(String),
}

impl ProcessError {
    pub fn message(&self) -> String {
        match self {
            ProcessError::TableFull => String::from("таблица процессов заполнена"),
            ProcessError::NotFound(pid) => format!("процесс {} не найден", pid),
            ProcessError::AlreadyManaged(pid) => format!("служба уже закреплена за процессом {}", pid),
            ProcessError::BadImage(e) => format!("образ не загружен: {}", e),
            ProcessError::Vfs(e) => format!("файловая система: {}", e),
        }
    }
}

/// Параметры создаваемого процесса.
#[derive(Debug, Clone)]
pub struct SpawnRequest {
    pub name: String,
    pub uid: u32,
    pub parent: u32,
    pub caps: u64,
    pub cwd: String,
    /// Путь к MEX-образу процесса.
    pub image_path: String,
}

/// Создаёт процесс и размещает его образ. Возвращает PID.
///
/// Порядок принципиален: сначала запись в таблицу, потом загрузка
/// образа, потом задача планировщика. Если образ не загрузился,
/// процесс не остаётся висеть в таблице.
pub fn spawn(req: &SpawnRequest) -> Result<u32, ProcessError> {
    spawn_inner(req, None, false)
}

/// Reserve a stable service identity atomically. This is a kernel-only
/// mechanism, not a user-facing capability or a restart policy.
pub fn spawn_managed(req: &SpawnRequest) -> Result<u32, ProcessError> {
    if req.name.trim().is_empty() || req.name.len() > 128 {
        return Err(ProcessError::BadImage(String::from("неверный идентификатор службы")));
    }
    spawn_inner(req, Some(req.name.as_str()), false)
}

/// The private-service worker must not replace a name with an unreaped exit:
/// its supervisor must first reconcile that exact zombie. This makes the
/// check atomic with reservation and leaves legacy kernel callers unchanged.
pub fn spawn_managed_no_zombie(req: &SpawnRequest) -> Result<u32, ProcessError> {
    if req.name.trim().is_empty() || req.name.len() > 128 {
        return Err(ProcessError::BadImage(String::from("неверный идентификатор службы")));
    }
    spawn_inner(req, Some(req.name.as_str()), true)
}

fn spawn_inner(req: &SpawnRequest, service: Option<&str>, block_zombies: bool) -> Result<u32, ProcessError> {
    let pid = {
        let mut next = NEXT_PID.lock();
        let pid = *next;
        *next = next.checked_add(1).ok_or(ProcessError::TableFull)?;
        pid
    };
    let mut table = PROCS.lock();
    if let Some(service) = service {
        if let Some(p) = table.iter().find(|p| (p.state.occupies_slot() || (block_zombies && p.state == ProcessState::Zombie))
            && p.service_identity.as_deref() == Some(service)) {
            return Err(ProcessError::AlreadyManaged(p.pid));
        }
    }
    let idx = table.iter().position(|p| !p.state.occupies_slot() && p.state != ProcessState::Zombie)
        .ok_or(ProcessError::TableFull)?;
    let p = &mut table[idx];
    *p = Process::blank(pid);
    p.name = req.name.clone();
    p.uid = req.uid;
    p.parent = req.parent;
    p.caps = req.caps;
    p.cwd = if req.cwd.is_empty() { String::from("/userdata") } else { req.cwd.clone() };
    p.state = ProcessState::Created;
    p.started_at_ms = crate::timer::uptime_ms();
    p.image_path = req.image_path.clone();
    p.service_identity = service.map(String::from);
    // Populate descriptors under the same lock as reservation: a concurrent
    // kill/reap cannot recycle the slot between reservation and initialization.
    let _ = p.fds.alloc(Fd { path: String::from("/dev/console"), read_only: true });
    let _ = p.fds.alloc(Fd { path: String::from("/dev/console"), read_only: false });
    Ok(pid)
}

/// Small allocation-free snapshot for the capability-checked process ABI.
/// Empty and reaped slots are not process identities.
#[derive(Debug, Clone, Copy, PartialEq, Eq)]
pub struct ProcessStatusSnapshot {
    pub pid: u32,
    pub state: ProcessState,
    pub exit_code: Option<i32>,
}
pub fn status_snapshot(pid: u32) -> Option<ProcessStatusSnapshot> {
    let table = PROCS.lock();
    let p = table.iter().find(|p| p.pid == pid && !matches!(p.state, ProcessState::Empty | ProcessState::Reaped))?;
    Some(ProcessStatusSnapshot { pid: p.pid, state: p.state, exit_code: p.exit_code })
}

/// Snapshot of a managed identity for supervisor reconciliation. Zombies
/// are intentionally excluded; they cannot block a replacement from starting.
#[derive(Debug, Clone)]
pub struct ManagedProcess {
    pub pid: u32,
    pub state: ProcessState,
    pub image_path: String,
    pub uid: u32,
    pub caps: u64,
}
/// Fixed-size, allocation-free identity snapshot, taken under one table lock.
/// A path too long for the ABI is rejected rather than silently truncated.
pub const MANAGED_PATH_MAX: usize = 256;
#[derive(Debug, Clone)]
pub struct ManagedSnapshot {
    pub pid: u32, pub state: ProcessState, pub uid: u32, pub caps: u64,
    pub path_len: usize, pub path: [u8; MANAGED_PATH_MAX],
}
pub fn managed_snapshot(service: &str) -> Result<Option<ManagedSnapshot>, ()> {
    let table = PROCS.lock();
    let Some(p) = table.iter().find(|p| p.state.occupies_slot() && p.service_identity.as_deref() == Some(service)) else { return Ok(None); };
    let bytes = p.image_path.as_bytes();
    if bytes.len() > MANAGED_PATH_MAX { return Err(()); }
    let mut result = ManagedSnapshot { pid: p.pid, state: p.state, uid: p.uid, caps: p.caps,
        path_len: bytes.len(), path: [0; MANAGED_PATH_MAX] };
    result.path[..bytes.len()].copy_from_slice(bytes);
    Ok(Some(result))
}
/// Enumerate live identities by monotonically increasing PID, without heap
/// allocation. A legacy path beyond the ABI bound is explicitly omitted, so a
/// manager can discover it but must not adopt it based on incomplete metadata.
#[derive(Debug, Clone)]
pub struct ManagedListing {
    pub pid: u32, pub state: ProcessState, pub uid: u32, pub caps: u64,
    pub name: [u8; 128], pub name_len: usize,
    pub path: [u8; MANAGED_PATH_MAX], pub path_len: usize, pub path_omitted: bool,
}
pub fn next_managed(after: u32) -> Option<ManagedListing> {
    let table = PROCS.lock();
    let p = table.iter().filter(|p| p.pid > after && p.state.occupies_slot() && p.service_identity.is_some())
        .min_by_key(|p| p.pid)?;
    let name = p.service_identity.as_ref()?.as_bytes();
    if name.len() > 128 { return None; } // spawn_managed enforces this invariant
    let image = p.image_path.as_bytes();
    let omitted = image.len() > MANAGED_PATH_MAX;
    let mut snapshot = ManagedListing { pid: p.pid, state: p.state, uid: p.uid, caps: p.caps,
        name: [0; 128], name_len: name.len(), path: [0; MANAGED_PATH_MAX],
        path_len: if omitted { 0 } else { image.len() }, path_omitted: omitted };
    snapshot.name[..name.len()].copy_from_slice(name);
    if !omitted { snapshot.path[..image.len()].copy_from_slice(image); }
    Some(snapshot)
}
/// Return the live PID without allocating while executing a syscall.
pub fn managed_pid(service: &str) -> Option<u32> {
    let table = PROCS.lock();
    table.iter().find(|p| p.state.occupies_slot() && p.service_identity.as_deref() == Some(service)).map(|p| p.pid)
}
pub fn managed_process(service: &str) -> Option<ManagedProcess> {
    let table = PROCS.lock();
    let p = table.iter().find(|p| p.state.occupies_slot() && p.service_identity.as_deref() == Some(service))?;
    Some(ManagedProcess { pid: p.pid, state: p.state, image_path: p.image_path.clone(), uid: p.uid, caps: p.caps })
}

/// Контекст запуска: PID процесса и точка входа MEX-образа.
/// Заполняется перед созданием задачи планировщика и выбирается
/// трамплином. Запуск строго последовательный — один за раз.
static LAUNCH: SpinLock<Option<(u32, u64)>> = SpinLock::new(None);

/// Размер области, занимаемой MEX-образом (см. MEX_MAX_SIZE в mex.rs).
const MEX_IMAGE_SIZE: u64 = 4 * 1024 * 1024;

/// PID процесса, который сейчас занимает фиксированную область MEX.
/// Формат MEX не позиционно-независим, поэтому область одна на систему.
static MEX_IN_USE: IrqSpinLock<Option<u32>> = IrqSpinLock::new(None);

/// Точка входа задачи нового процесса. Берёт контекст запуска,
/// исполняет образ и помечает процесс завершённым.
extern "C" fn launch_trampoline() {
    let (pid, entry) = match LAUNCH.lock().take() {
        Some(v) => v,
        None => return,
    };
    // Ring 3: таблица MexApi указывает на стабы в shim-странице,
    // каждый вызов API — syscall. Падение программы завершает
    // процесс, а не ядро.
    let code: i32 = crate::mex::run_ring3(entry) as i32;
    notify_exit_by_sched(crate::sched::current_id(), pid, code);
}

/// Загружает образ процесса и создаёт для него задачу планировщика.
///
/// MEX uses the legacy shared mapping; static PIE ELF uses private CPL3 pages.
pub fn exec(pid: u32) -> Result<(), ProcessError> { exec_inner(pid, false) }

/// Service ABI entry point: never dispatch a disguised MEX image to the
/// legacy shared address space, regardless of its path or filename.
pub fn exec_private(pid: u32) -> Result<(), ProcessError> { exec_inner(pid, true) }

fn exec_inner(pid: u32, private_only: bool) -> Result<(), ProcessError> {
    let path = {
        let table = PROCS.lock();
        let p = table
            .iter()
            .find(|p| p.pid == pid)
            .ok_or(ProcessError::NotFound(pid))?;
        p.image_path.clone()
    };

    if path.is_empty() {
        return Err(ProcessError::BadImage(String::from("не задан путь к образу")));
    }

    let img = crate::vfs::read_file(&path).map_err(|e| ProcessError::Vfs(e.message()))?;

    let is_mex = path.ends_with(".mex") || crate::mex::is_mex_image(&img);
    if private_only && is_mex {
        return Err(ProcessError::BadImage(String::from("legacy MEX не разрешён для приватной службы")));
    }

    if !is_mex {
        let mut space = crate::sched::new_user_address_space()
            .map_err(|_| ProcessError::BadImage(String::from("не удалось создать адресное пространство")))?;
        let loaded = crate::linux::elf::load_private(&img, &mut space)
            .map_err(ProcessError::BadImage)?;
        // Disable preemption until the scheduler slot and process record are
        // linked: otherwise a short-lived ELF can exit before mark_running.
        return crate::sync::without_interrupts(|| {
            let mut table = PROCS.lock();
            let p = table.iter_mut().find(|p| p.pid == pid && p.state == ProcessState::Created)
                .ok_or(ProcessError::NotFound(pid))?;
            let slot = crate::sched::spawn_private_user_pid(&p.name, loaded.entry,
                loaded.stack_top, space, pid).ok_or(ProcessError::TableFull)?;
            p.sched_id = Some(slot);
            if p.caps & cap::HEARTBEAT != 0 {
                p.heartbeat = Some(crate::process_heartbeat::Heartbeat::new(crate::timer::uptime_ms()));
            }
            p.state = ProcessState::Running;
            Ok(())
        });
    }

    // MEX слинкован на фиксированный адрес и не является PIC, поэтому
    // такой образ нельзя разместить в адресном пространстве процесса —
    // он обязан лечь ровно по адресу линковки. Одновременно может
    // исполняться только один MEX-процесс.
    let entry = {
        let mut guard = MEX_IN_USE.lock();
        if let Some(other) = *guard {
            return Err(ProcessError::BadImage(format!(
                "MEX-образ не позиционно-независим: область занята процессом {}",
                other
            )));
        }
        let e = crate::mex::load_into(&img, crate::mex::load_address(), MEX_IMAGE_SIZE)
            .map_err(|e| {
                crate::diag::error(
                    crate::diag::ErrorCode::new(crate::diag::Subsystem::Elf, 6),
                    &format!("MEX {}: {}", path, e),
                );
                ProcessError::BadImage(e)
            })?;
        *guard = Some(pid);
        e
    };

    *LAUNCH.lock() = Some((pid, entry));

    let name = {
        let table = PROCS.lock();
        table
            .iter()
            .find(|p| p.pid == pid)
            .map(|p| p.name.clone())
            .unwrap_or_default()
    };

    match crate::sched::spawn_pid(&name, launch_trampoline, pid) {
        Some(sid) => mark_running(pid, sid),
        None => {
            *LAUNCH.lock() = None;
            Err(ProcessError::TableFull)
        }
    }
}

/// Отмечает, что образ процесса загружен и задача создана в планировщике.
pub fn mark_running(pid: u32, sched_id: usize) -> Result<(), ProcessError> {
    let mut table = PROCS.lock();
    let p = table
        .iter_mut()
        .find(|p| p.pid == pid)
        .ok_or(ProcessError::NotFound(pid))?;
    if p.state != ProcessState::Created {
        return Err(ProcessError::BadImage(String::from("процесс уже запущен или завершён")));
    }
    p.sched_id = Some(sched_id);
    if p.caps & cap::HEARTBEAT != 0 {
        p.heartbeat = Some(crate::process_heartbeat::Heartbeat::new(crate::timer::uptime_ms()));
    }
    p.state = ProcessState::Running;
    Ok(())
}
/// Завершает процесс. Задача планировщика тоже снимается.
pub fn kill(pid: u32, code: i32) -> Result<(), ProcessError> {
    crate::sync::without_interrupts(|| {
    let sched_id = {
        let mut table = PROCS.lock();
        let p = table
            .iter_mut()
            .find(|p| p.pid == pid && p.state != ProcessState::Empty && p.state != ProcessState::Reaped)
            .ok_or(ProcessError::NotFound(pid))?;
        // A finished scheduler slot may already belong to a different task.
        // Repeated kills must not terminate that new occupant or change status.
        if p.state == ProcessState::Zombie { return Ok(()); }
        p.exit_code = Some(code);
        p.state = ProcessState::Zombie;
        p.fds = FdTable::new();
        p.sched_id
    };
    // Освобождаем фиксированную область MEX, если её занимал этот процесс.
    {
        let mut guard = MEX_IN_USE.lock();
        if *guard == Some(pid) {
            *guard = None;
        }
    }
    if let Some(id) = sched_id {
        crate::sched::terminate(id);
    }
    crate::process_ipc::purge(pid);
    crate::service_rpc::purge(pid);
    Ok(())
    })
}

/// Сообщает о завершении задачи планировщика. Вызывается из
/// `sched::exit_current`, чтобы процесс не оставался «живым» после
/// смерти своей нити.
pub fn notify_exit(sched_id: usize, code: i32) {
    let pid = {
        let table = PROCS.lock();
        table
            .iter()
            .find(|p| p.state == ProcessState::Running && p.sched_id == Some(sched_id))
            .map(|p| p.pid)
    };
    if let Some(pid) = pid {
        let _ = kill(pid, code);
    }
}

/// Completes an isolated task from a syscall/fault without touching the
/// scheduler or legacy MEX locks. Safe when called with interrupts disabled.
pub fn notify_private_exit(sched_id: usize, code: i32) {
    let pid = {
        let mut table = PROCS.lock();
        if let Some(p) = table.iter_mut().find(|p| p.state == ProcessState::Running && p.sched_id == Some(sched_id)) {
            p.exit_code = Some(code);
            p.state = ProcessState::Zombie;
            p.fds = FdTable::new();
            Some(p.pid)
        } else { None }
    };
    if let Some(pid) = pid { crate::process_ipc::purge(pid); crate::service_rpc::purge(pid); }
}

/// То же, но PID уже известен вызывающему (трамплин запуска).
fn notify_exit_by_sched(_sched_id: usize, pid: u32, code: i32) {
    let _ = kill(pid, code);
}

/// Освобождает слот завершённого процесса (аналог `wait`).
pub fn reap(pid: u32) -> Result<Option<i32>, ProcessError> {
    let mut table = PROCS.lock();
    let p = table
        .iter_mut()
        .find(|p| p.pid == pid)
        .ok_or(ProcessError::NotFound(pid))?;
    if p.state != ProcessState::Zombie {
        return Ok(None);
    }
    let code = p.exit_code;
    *p = Process::blank(pid);
    p.state = ProcessState::Reaped;
    Ok(code)
}

/// Reap only the exact named managed zombie. The identity, PID, state and
/// mutation are checked under one lock so a replacement is never reaped.
pub fn reap_managed(service: &str, pid: u32) -> Result<i32, i32> {
    let mut table = PROCS.lock();
    let Some(p) = table.iter_mut().find(|p| p.pid == pid && p.service_identity.as_deref() == Some(service)
        && !matches!(p.state, ProcessState::Empty | ProcessState::Reaped)) else { return Err(-2); };
    if p.state != ProcessState::Zombie { return Err(-11); }
    let Some(code) = p.exit_code else { return Err(-5); };
    *p = Process::blank(pid);
    p.state = ProcessState::Reaped;
    Ok(code)
}

/// Return the least managed zombie PID strictly greater than the cursor.
/// PIDs never wrap or repeat. A rescan is required for later exits.
pub fn next_managed_zombie(after: u32) -> Option<(u32, i32, [u8; 128], usize)> {
    let table = PROCS.lock();
    let p = table.iter().filter(|p| p.pid > after && p.state == ProcessState::Zombie
        && p.service_identity.is_some() && p.exit_code.is_some()).min_by_key(|p| p.pid)?;
    let bytes = p.service_identity.as_ref()?.as_bytes();
    if bytes.len() > 128 { return None; } // spawn_managed enforces this bound
    let mut name = [0u8; 128];
    name[..bytes.len()].copy_from_slice(bytes);
    Some((p.pid, p.exit_code?, name, bytes.len()))
}

/// Снимок состояния процесса для отчётов.
#[derive(Debug, Clone)]
pub struct ProcInfo {
    pub pid: u32,
    pub uid: u32,
    pub parent: u32,
    pub name: String,
    pub state: ProcessState,
    pub caps: u64,
    pub cwd: String,
    pub open_fds: usize,
    pub sched_id: Option<usize>,
    pub exit_code: Option<i32>,
    pub started_at_ms: u64,
    /// Last authenticated heartbeat; None means none has been received.
    pub last_heartbeat_ms: Option<u64>,
    /// Код последней ошибки (значение `diag::ErrorCode`), 0 — ошибок не было.
    pub last_error_code: u32,
    /// Описание последней ошибки.
    pub last_error: String,
}

/// Список живых и завершённых, но не пожнатых процессов.
pub fn list() -> Vec<ProcInfo> {
    let table = PROCS.lock();
    table
        .iter()
        .filter(|p| p.state != ProcessState::Empty && p.state != ProcessState::Reaped)
        .map(|p| ProcInfo {
            pid: p.pid,
            uid: p.uid,
            parent: p.parent,
            name: p.name.clone(),
            state: p.state,
            caps: p.caps,
            cwd: p.cwd.clone(),
            open_fds: p.fds.open_count(),
            sched_id: p.sched_id,
            exit_code: p.exit_code,
            started_at_ms: p.started_at_ms,
            last_heartbeat_ms: p.heartbeat.and_then(|h| h.last_ms()),
            last_error_code: p.last_error_code,
            last_error: p.last_error.clone(),
        })
        .collect()
}

/// Снимок одного процесса.
pub fn info(pid: u32) -> Result<ProcInfo, ProcessError> {
    let table = PROCS.lock();
    let p = table
        .iter()
        .find(|p| p.pid == pid)
        .ok_or(ProcessError::NotFound(pid))?;
    Ok(ProcInfo {
        pid: p.pid,
        uid: p.uid,
        parent: p.parent,
        name: p.name.clone(),
        state: p.state,
        caps: p.caps,
        cwd: p.cwd.clone(),
        open_fds: p.fds.open_count(),
        sched_id: p.sched_id,
        exit_code: p.exit_code,
        started_at_ms: p.started_at_ms,
        last_heartbeat_ms: p.heartbeat.and_then(|h| h.last_ms()),
        last_error_code: p.last_error_code,
        last_error: p.last_error.clone(),
    })
}

// ==================== Доступ из кода процесса ====================

/// PID процесса, исполняющегося сейчас, если он известен.
pub fn current_pid() -> Option<u32> {
    let sid = crate::sched::current_id();
    let table = PROCS.lock();
    table
        .iter()
        .find(|p| p.sched_id == Some(sid) && p.state.occupies_slot())
        .map(|p| p.pid)
}

/// Authenticates the current task and checks both endpoints under one lock.
/// Only a running process with RECEIVE can be a mailbox destination.
pub fn ipc_sender_and_target(target: u32) -> Option<u32> {
    let sid = crate::sched::current_id();
    let table = PROCS.lock();
    let sender = table.iter().find(|p| p.state == ProcessState::Running && p.sched_id == Some(sid)
        && p.caps & cap::IPC_SEND != 0)?;
    table.iter().find(|p| p.pid == target && p.state == ProcessState::Running
        && p.caps & cap::IPC_RECEIVE != 0)?;
    Some(sender.pid)
}
pub fn ipc_receiver() -> Option<u32> {
    let sid = crate::sched::current_id();
    let table = PROCS.lock();
    table.iter().find(|p| p.state == ProcessState::Running && p.sched_id == Some(sid)
        && p.caps & cap::IPC_RECEIVE != 0).map(|p| p.pid)
}

pub fn pid_has_capability(pid: u32, capability: u64) -> bool {
    let table = PROCS.lock();
    table.iter().any(|p| p.pid == pid && p.state == ProcessState::Running
        && p.caps & capability == capability)
}

/// Delegation never adds rights the caller lacks and never grants supervisor
/// authority. A zero grant does not require the delegation capability.
pub fn pid_can_delegate(pid: u32, grant: u64) -> bool {
    let table = PROCS.lock();
    let Some(p) = table.iter().find(|p| p.pid == pid && p.state == ProcessState::Running) else { return false; };
    grant == 0 || (p.caps & cap::DELEGATE_SERVICES != 0
        && grant & !cap::DELEGABLE == 0 && grant & !p.caps == 0)
}

pub fn current_has_capability(capability: u64) -> bool {
    let sid = crate::sched::current_id();
    let table = PROCS.lock();
    table.iter().any(|p| p.state == ProcessState::Running && p.sched_id == Some(sid)
        && p.caps & capability == capability)
}

/// Record only the calling task's heartbeat; no user-supplied PID or time.
pub fn heartbeat_current() -> bool {
    let sid = crate::sched::current_id();
    let mut table = PROCS.lock();
    let Some(p) = table.iter_mut().find(|p| p.state == ProcessState::Running && p.sched_id == Some(sid)
        && p.caps & cap::HEARTBEAT != 0) else { return false; };
    let Some(hb) = p.heartbeat.as_mut() else { return false; };
    hb.record(crate::timer::uptime_ms());
    true
}

/// Mechanism for a future monitor; it does not kill or restart processes.
/// None means the PID is absent, not running, or has no heartbeat capability.
pub fn heartbeat_health(pid: u32, timeout_ms: u64) -> Option<crate::process_heartbeat::Health> {
    let table = PROCS.lock();
    let p = table.iter().find(|p| p.pid == pid && p.state == ProcessState::Running)?;
    Some(p.heartbeat?.health(crate::timer::uptime_ms(), timeout_ms))
}

/// Observe a managed process's authenticated heartbeat without transferring
/// supervision policy into the kernel. PID is never reused and may be stale.
pub fn managed_heartbeat(pid: u32, timeout_ms: u64) -> Result<(crate::process_heartbeat::Health, Option<u64>, u64), i32> {
    let table = PROCS.lock();
    let Some(p) = table.iter().find(|p| p.pid == pid && p.state == ProcessState::Running && p.service_identity.is_some()) else { return Err(-2); };
    let Some(hb) = p.heartbeat else { return Err(-95); };
    let now = crate::timer::uptime_ms();
    Ok((hb.health(now, timeout_ms), hb.last_ms(), now))
}

/// Parent of the current running process, derived from the process table.
pub fn current_parent() -> Option<u32> {
    let sid = crate::sched::current_id();
    let table = PROCS.lock();
    table.iter().find(|p| p.state == ProcessState::Running && p.sched_id == Some(sid)).map(|p| p.parent)
}

/// Имя процесса по PID.
///
/// Через `try_lock`: вызывается из обработчиков исключений и из отчёта об
/// отказе, где обычный `lock()` на занятой таблице означал бы зависание
/// внутри обработчика сбоя.
pub fn name_of(pid: u32) -> Option<String> {
    if pid == 0 {
        return None;
    }
    let table = PROCS.try_lock()?;
    table
        .iter()
        .find(|p| p.pid == pid && p.state != ProcessState::Empty)
        .map(|p| p.name.clone())
}

/// Записывает последнюю ошибку процесса.
///
/// Её показывают Диспетчер задач и карточка процесса в Центре ошибок.
/// Через `try_lock` по той же причине, что и `name_of`.
pub fn record_crash(pid: u32, code: crate::diag::ErrorCode, detail: &str) {
    let Some(mut table) = PROCS.try_lock() else {
        return;
    };
    if let Some(p) = table.iter_mut().find(|p| p.pid == pid && p.state != ProcessState::Empty) {
        p.last_error_code = code.0;
        p.last_error = String::from(detail);
    }
}
// ==================== Файловые операции процесса ====================

/// Открывает файл от имени процесса: проверяет возможность и
/// регистрирует дескриптор.
pub fn open(pid: u32, path: &str, write: bool) -> Result<usize, ProcessError> {
    let abs = {
        let table = PROCS.lock();
        let p = table
            .iter()
            .find(|p| p.pid == pid)
            .ok_or(ProcessError::NotFound(pid))?;
        p.resolve(path)
    };

    let st = crate::vfs::stat(&abs).map_err(|e| ProcessError::Vfs(e.message()))?;

    if write {
        if st.read_only {
            return Err(ProcessError::Vfs(format!("раздел только для чтения: {}", abs)));
        }
        let caps = {
            let table = PROCS.lock();
            table.iter().find(|p| p.pid == pid).map(|p| p.caps).unwrap_or(0)
        };
        if caps & cap::WRITE_USERDATA == 0 {
            return Err(ProcessError::Vfs(String::from("нет права записи (cap WRITE_USERDATA)")));
        }
    }

    let fd = Fd {
        path: abs,
        read_only: !write,
    };

    let mut table = PROCS.lock();
    let p = table
        .iter_mut()
        .find(|p| p.pid == pid)
        .ok_or(ProcessError::NotFound(pid))?;
    p.fds.alloc(fd).ok_or(ProcessError::TableFull)
}

/// Закрывает дескриптор.
pub fn close(pid: u32, num: usize) -> Result<(), ProcessError> {
    let mut table = PROCS.lock();
    let p = table
        .iter_mut()
        .find(|p| p.pid == pid)
        .ok_or(ProcessError::NotFound(pid))?;
    if p.fds.close(num) {
        Ok(())
    } else {
        Err(ProcessError::NotFound(pid))
    }
}

/// Читает файл по дескриптору.
pub fn read_fd(pid: u32, num: usize) -> Result<Vec<u8>, ProcessError> {
    let path = {
        let table = PROCS.lock();
        let p = table
            .iter()
            .find(|p| p.pid == pid)
            .ok_or(ProcessError::NotFound(pid))?;
        let fd = p.fds.get(num).ok_or(ProcessError::NotFound(pid))?;
        fd.path.clone()
    };
    crate::vfs::read_file(&path).map_err(|e| ProcessError::Vfs(e.message()))
}

/// Пишет файл по дескриптору.
pub fn write_fd(pid: u32, num: usize, data: &[u8]) -> Result<(), ProcessError> {
    let path = {
        let table = PROCS.lock();
        let p = table
            .iter()
            .find(|p| p.pid == pid)
            .ok_or(ProcessError::NotFound(pid))?;
        let fd = p.fds.get(num).ok_or(ProcessError::NotFound(pid))?;
        if fd.read_only {
            return Err(ProcessError::Vfs(String::from("дескриптор открыт только для чтения")));
        }
        fd.path.clone()
    };
    crate::vfs::write_file(&path, data).map_err(|e| ProcessError::Vfs(e.message()))
}

// ==================== CLI ====================

/// `ps` — список процессов.
pub fn cmd_ps() {
    let procs = list();
    if procs.is_empty() {
        crate::println!("  Процессов нет.");
        return;
    }
    let now = crate::timer::uptime_ms();
    crate::println!("  PID   UID   PPID  STATE     TASK  FDS  CAPS  ВОЗР(с)  NAME");
    for p in procs.iter() {
        let age_s = now.saturating_sub(p.started_at_ms) / 1000;
        let task = match p.sched_id {
            Some(id) => alloc::format!("{}", id),
            None => String::from("-"),
        };
        crate::println!(
            "  {:<5} {:<5} {:<5} {:<9} {:<5} {:<4} {:<#5x} {:<8} {}",
            p.pid,
            p.uid,
            p.parent,
            p.state.as_str(),
            task,
            p.open_fds,
            p.caps,
            age_s,
            p.name
        );
        if !p.cwd.is_empty() && p.cwd != "/" {
            crate::println!("        каталог: {}", p.cwd);
        }
        if p.last_error_code != 0 {
            crate::println!(
                "        последняя ошибка: {} {}",
                crate::diag::ErrorCode(p.last_error_code).as_string(),
                p.last_error
            );
        }
    }
    crate::println!("  Всего: {}", procs.len());
}

/// `kill <pid>` — завершить процесс.
pub fn cmd_kill(arg: &str) {
    let pid: u32 = match arg.trim().parse() {
        Ok(v) => v,
        Err(_) => {
            crate::println!("  kill <pid> — завершить процесс");
            return;
        }
    };
    match kill(pid, -9) {
        Ok(()) => crate::println!("  Процесс {} завершён.", pid),
        Err(e) => crate::println!("  {}", e.message()),
    }
}
