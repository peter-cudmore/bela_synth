use std::ffi::CString;
use std::os::raw::c_char;
use std::ptr;
use std::sync::atomic::{AtomicU32, Ordering};
use std::sync::Arc;

use serde_json::Value;

use crate::abi::*;
use crate::patch_json::{apply_config_value, apply_patch_value};

#[derive(Clone)]
pub(crate) struct Ipc {
    next_request_id: Arc<AtomicU32>,
}

#[derive(Debug)]
#[allow(dead_code)]
pub(crate) enum IpcError {
    Unavailable,
    Os(&'static str, std::io::Error),
    InvalidState(&'static str),
}

#[derive(Clone, Copy)]
#[allow(dead_code)]
pub(crate) struct SharedSnapshot {
    pub(crate) owner_epoch: u64,
    pub(crate) state: BassSynthSharedState,
    pub(crate) config: BassSynthConfig,
    pub(crate) patch_bank: BassSynthPatchBank,
}

impl Ipc {
    pub(crate) fn new() -> Self {
        Self {
            next_request_id: Arc::new(AtomicU32::new(1)),
        }
    }

    pub(crate) fn snapshot(&self) -> Result<SharedSnapshot, IpcError> {
        self.with_region(false, |region| {
            let header = region.header;
            if header.magic != BASS_SYNTH_SHM_ABI_MAGIC as u32
                || header.abi_version != BASS_SYNTH_SHM_ABI_VERSION as u16
            {
                return Err(IpcError::InvalidState("ABI mismatch"));
            }

            loop {
                let state_before = region.state;
                let config = region.config;
                let patch_bank = region.patch_bank;
                let state_after = region.state;
                if state_before.patch_bank_sequence == state_after.patch_bank_sequence
                    && state_before.current_patch_sequence == state_after.current_patch_sequence
                    && state_before.config_sequence == state_after.config_sequence
                    && state_before.current_slot == state_after.current_slot
                {
                    return Ok(SharedSnapshot {
                        owner_epoch: header.owner_epoch,
                        state: state_after,
                        config,
                        patch_bank,
                    });
                }
            }
        })
    }

    pub(crate) fn update_patch_slot(&self, slot: u32, body: &Value) -> Result<bool, IpcError> {
        self.with_region(true, |region| {
            if slot >= BASS_SYNTH_MAX_PATCHES as u32 {
                return Err(IpcError::InvalidState("invalid slot"));
            }
            let current_slot = region.state.current_slot as u32;
            let patch = &mut region.patch_bank.patches[slot as usize];
            apply_patch_value(patch, body);
            region.state.patch_bank_sequence = region.state.patch_bank_sequence.wrapping_add(1);
            let is_current_slot = slot == current_slot;
            if is_current_slot {
                region.state.current_patch_sequence =
                    region.state.current_patch_sequence.wrapping_add(1);
            }
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok(is_current_slot)
        })
    }

    pub(crate) fn update_current_patch(
        &self,
        body: &Value,
    ) -> Result<(u32, BassSynthPatch), IpcError> {
        self.with_region(true, |region| {
            let slot = region.state.current_slot as usize;
            if slot >= BASS_SYNTH_MAX_PATCHES as usize {
                return Err(IpcError::InvalidState("invalid current slot"));
            }
            let patch = &mut region.patch_bank.patches[slot];
            apply_patch_value(patch, body);
            region.state.patch_bank_sequence = region.state.patch_bank_sequence.wrapping_add(1);
            region.state.current_patch_sequence =
                region.state.current_patch_sequence.wrapping_add(1);
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok((slot as u32, *patch))
        })
    }

    pub(crate) fn update_config(&self, body: &Value) -> Result<(), IpcError> {
        self.with_region(true, |region| {
            apply_config_value(&mut region.config, body);
            region.state.config_sequence = region.state.config_sequence.wrapping_add(1);
            region.state.last_command_status = BASS_SYNTH_COMMAND_STATUS_OK as i16;
            Ok(())
        })
    }

    pub(crate) fn post_state_signal(&self) -> Result<(), IpcError> {
        let name = c_string(BASS_SYNTH_STATE_SEMAPHORE_NAME)?;
        unsafe {
            let sem = libc::sem_open(name.as_ptr(), 0);
            if sem == libc::SEM_FAILED {
                return Err(last_os_error("sem_open"));
            }
            let result = libc::sem_post(sem);
            let close_result = libc::sem_close(sem);
            if result != 0 {
                return Err(last_os_error("sem_post"));
            }
            if close_result != 0 {
                return Err(last_os_error("sem_close"));
            }
        }
        Ok(())
    }

    pub(crate) fn send_command(
        &self,
        command_type: u16,
        flags: u16,
        slot: u32,
    ) -> Result<(), IpcError> {
        let snapshot = self.snapshot()?;
        let request_id = self.next_request_id.fetch_add(1, Ordering::Relaxed);
        let message = BassSynthCommandMessage {
            size: std::mem::size_of::<BassSynthCommandMessage>() as u32,
            request_id,
            command_type,
            flags,
            slot,
            patch_bank_sequence: snapshot.state.patch_bank_sequence,
            config_sequence: snapshot.state.config_sequence,
        };

        let name = c_string(BASS_SYNTH_COMMAND_QUEUE_NAME)?;
        unsafe {
            let queue = libc::mq_open(name.as_ptr(), libc::O_WRONLY | libc::O_NONBLOCK);
            if queue == -1 {
                return Err(last_os_error("mq_open"));
            }
            let send_result = libc::mq_send(
                queue,
                (&message as *const BassSynthCommandMessage).cast::<c_char>(),
                std::mem::size_of::<BassSynthCommandMessage>(),
                0,
            );
            let close_result = libc::mq_close(queue);
            if send_result != 0 {
                return Err(last_os_error("mq_send"));
            }
            if close_result != 0 {
                return Err(last_os_error("mq_close"));
            }
        }
        Ok(())
    }

    pub(crate) fn drain_events(&self) -> Result<Vec<BassSynthEventMessage>, IpcError> {
        let name = c_string(BASS_SYNTH_EVENT_QUEUE_NAME)?;
        unsafe {
            let queue = libc::mq_open(name.as_ptr(), libc::O_RDONLY | libc::O_NONBLOCK);
            if queue == -1 {
                return Err(last_os_error("mq_open"));
            }

            let mut events = Vec::new();
            loop {
                let mut event: BassSynthEventMessage = std::mem::zeroed();
                let mut priority = 0u32;
                let result = libc::mq_receive(
                    queue,
                    (&mut event as *mut BassSynthEventMessage).cast::<c_char>(),
                    std::mem::size_of::<BassSynthEventMessage>(),
                    &mut priority,
                );
                if result < 0 {
                    let error = std::io::Error::last_os_error();
                    if error.kind() == std::io::ErrorKind::WouldBlock {
                        break;
                    }
                    let _ = libc::mq_close(queue);
                    return Err(IpcError::Os("mq_receive", error));
                }
                if result as usize == std::mem::size_of::<BassSynthEventMessage>()
                    && event.size as usize == std::mem::size_of::<BassSynthEventMessage>()
                {
                    events.push(event);
                }
            }

            if libc::mq_close(queue) != 0 {
                return Err(last_os_error("mq_close"));
            }
            Ok(events)
        }
    }

    fn with_region<T>(
        &self,
        writable: bool,
        f: impl FnOnce(&mut BassSynthSharedRegion) -> Result<T, IpcError>,
    ) -> Result<T, IpcError> {
        let name = c_string(BASS_SYNTH_STATE_SHM_OBJECT_NAME)?;
        unsafe {
            let flags = if writable {
                libc::O_RDWR
            } else {
                libc::O_RDONLY
            };
            let fd = libc::shm_open(name.as_ptr(), flags, 0);
            if fd < 0 {
                return Err(last_os_error("shm_open"));
            }
            let prot = if writable {
                libc::PROT_READ | libc::PROT_WRITE
            } else {
                libc::PROT_READ
            };
            let mapping = libc::mmap(
                ptr::null_mut(),
                std::mem::size_of::<BassSynthSharedRegion>(),
                prot,
                libc::MAP_SHARED,
                fd,
                0,
            );
            if mapping == libc::MAP_FAILED {
                let error = last_os_error("mmap");
                libc::close(fd);
                return Err(error);
            }

            let region = &mut *mapping.cast::<BassSynthSharedRegion>();
            let result = f(region);
            let unmap_result = libc::munmap(mapping, std::mem::size_of::<BassSynthSharedRegion>());
            let close_result = libc::close(fd);
            if unmap_result != 0 {
                return Err(last_os_error("munmap"));
            }
            if close_result != 0 {
                return Err(last_os_error("close"));
            }
            result
        }
    }
}

fn c_string(value: &str) -> Result<CString, IpcError> {
    CString::new(value).map_err(|_| IpcError::InvalidState("invalid c string"))
}

fn last_os_error(op: &'static str) -> IpcError {
    let error = std::io::Error::last_os_error();
    if error.kind() == std::io::ErrorKind::NotFound {
        IpcError::Unavailable
    } else {
        IpcError::Os(op, error)
    }
}

#[cfg(test)]
pub(crate) mod test_support {
    use std::ffi::CString;
    use std::os::raw::c_char;
    use std::ptr;
    use std::sync::{Mutex, OnceLock};

    use axum::Router;
    use libc::mqd_t;
    use tempfile::TempDir;

    use crate::abi::*;
    use crate::patch_json::write_c_string;
    use crate::web::{build_router, AppState};

    pub(crate) fn test_guard() -> std::sync::MutexGuard<'static, ()> {
        static LOCK: OnceLock<Mutex<()>> = OnceLock::new();
        LOCK.get_or_init(|| Mutex::new(())).lock().unwrap()
    }

    pub(crate) struct TestEnv {
        temp_dir: TempDir,
        command_queue: mqd_t,
        event_queue: mqd_t,
        semaphore: *mut libc::sem_t,
    }

    impl TestEnv {
        pub(crate) fn new() -> Self {
            unsafe {
                libc::mq_unlink(
                    CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME)
                        .unwrap()
                        .as_ptr(),
                );
                libc::mq_unlink(CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap().as_ptr());
                libc::shm_unlink(
                    CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME)
                        .unwrap()
                        .as_ptr(),
                );
                libc::sem_unlink(
                    CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME)
                        .unwrap()
                        .as_ptr(),
                );
            }

            let temp_dir = TempDir::new().unwrap();
            std::fs::write(temp_dir.path().join("index.html"), "<html>ok</html>").unwrap();

            let shm_name = CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME).unwrap();
            let sem_name = CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME).unwrap();
            let cmd_name = CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME).unwrap();
            let evt_name = CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap();

            unsafe {
                let shm_fd = libc::shm_open(shm_name.as_ptr(), libc::O_CREAT | libc::O_RDWR, 0o600);
                assert!(shm_fd >= 0);
                assert_eq!(
                    libc::ftruncate(shm_fd, std::mem::size_of::<BassSynthSharedRegion>() as i64),
                    0
                );
                let mapping = libc::mmap(
                    ptr::null_mut(),
                    std::mem::size_of::<BassSynthSharedRegion>(),
                    libc::PROT_READ | libc::PROT_WRITE,
                    libc::MAP_SHARED,
                    shm_fd,
                    0,
                );
                assert_ne!(mapping, libc::MAP_FAILED);
                let region = &mut *mapping.cast::<BassSynthSharedRegion>();
                ptr::write_bytes(region as *mut BassSynthSharedRegion, 0, 1);
                region.header.magic = BASS_SYNTH_SHM_ABI_MAGIC as u32;
                region.header.abi_version = BASS_SYNTH_SHM_ABI_VERSION as u16;
                region.header.region_size = std::mem::size_of::<BassSynthSharedRegion>() as u32;
                region.header.owner_epoch = 1;
                region.state.current_slot = 0;
                region.patch_bank.count = 1;
                region.patch_bank.current_slot = 0;
                write_c_string(&mut region.config.midi_port, "hw:1,0,0");
                write_c_string(&mut region.config.patches_dir, "/tmp/patches");
                write_c_string(&mut region.patch_bank.patches[0].name, "Init");
                region.patch_bank.patches[0].osc1_gain = 1.0;
                region.patch_bank.patches[0].amp_gain = 0.8;
                region.patch_bank.patches[0].filter_cutoff = 2000.0;
                region.patch_bank.patches[0].filter_mode = LP;
                region.patch_bank.patches[0].glide_mode = GLIDE_OFF;
                region.patch_bank.patches[0].lfo.waveform = LFO_SIN;
                region.patch_bank.patches[0].effects.compressor.attack =
                    crate::patch_json::COMPRESSOR_MIN_TIME_SECONDS as f32;
                region.patch_bank.patches[0].effects.compressor.release = 0.1;
                assert_eq!(
                    libc::munmap(mapping, std::mem::size_of::<BassSynthSharedRegion>()),
                    0
                );
                assert_eq!(libc::close(shm_fd), 0);

                let semaphore = libc::sem_open(sem_name.as_ptr(), libc::O_CREAT, 0o600, 0);
                assert_ne!(semaphore, libc::SEM_FAILED);

                let mut command_attr: libc::mq_attr = std::mem::zeroed();
                command_attr.mq_maxmsg = 8;
                command_attr.mq_msgsize = std::mem::size_of::<BassSynthCommandMessage>() as _;
                let command_queue = libc::mq_open(
                    cmd_name.as_ptr(),
                    libc::O_CREAT | libc::O_RDWR | libc::O_NONBLOCK,
                    0o600,
                    &command_attr,
                );
                assert_ne!(command_queue, -1);

                let mut event_attr: libc::mq_attr = std::mem::zeroed();
                event_attr.mq_maxmsg = 8;
                event_attr.mq_msgsize = std::mem::size_of::<BassSynthEventMessage>() as _;
                let event_queue = libc::mq_open(
                    evt_name.as_ptr(),
                    libc::O_CREAT | libc::O_RDWR | libc::O_NONBLOCK,
                    0o600,
                    &event_attr,
                );
                assert_ne!(event_queue, -1);

                Self {
                    temp_dir,
                    command_queue,
                    event_queue,
                    semaphore,
                }
            }
        }

        pub(crate) fn app(&self) -> Router {
            build_router(AppState::new(self.temp_dir.path().to_path_buf()))
        }

        pub(crate) fn recv_command(&self) -> BassSynthCommandMessage {
            unsafe {
                let mut message: BassSynthCommandMessage = std::mem::zeroed();
                let n = libc::mq_receive(
                    self.command_queue,
                    (&mut message as *mut BassSynthCommandMessage).cast::<c_char>(),
                    std::mem::size_of::<BassSynthCommandMessage>(),
                    ptr::null_mut(),
                );
                assert_eq!(n as usize, std::mem::size_of::<BassSynthCommandMessage>());
                message
            }
        }
    }

    impl Drop for TestEnv {
        fn drop(&mut self) {
            unsafe {
                libc::mq_close(self.command_queue);
                libc::mq_close(self.event_queue);
                libc::sem_close(self.semaphore);
                libc::mq_unlink(
                    CString::new(BASS_SYNTH_COMMAND_QUEUE_NAME)
                        .unwrap()
                        .as_ptr(),
                );
                libc::mq_unlink(CString::new(BASS_SYNTH_EVENT_QUEUE_NAME).unwrap().as_ptr());
                libc::shm_unlink(
                    CString::new(BASS_SYNTH_STATE_SHM_OBJECT_NAME)
                        .unwrap()
                        .as_ptr(),
                );
                libc::sem_unlink(
                    CString::new(BASS_SYNTH_STATE_SEMAPHORE_NAME)
                        .unwrap()
                        .as_ptr(),
                );
            }
        }
    }
}

#[cfg(test)]
mod tests {
    use super::Ipc;
    use crate::abi::BASS_SYNTH_COMMAND_APPLY_SHARED_STATE;
    use crate::ipc::test_support::{test_guard, TestEnv};

    #[test]
    fn ipc_helpers_work_in_test_env() {
        let _guard = test_guard();
        let _env = TestEnv::new();
        let ipc = Ipc::new();
        assert!(ipc.post_state_signal().is_ok());
        assert!(ipc
            .send_command(BASS_SYNTH_COMMAND_APPLY_SHARED_STATE as u16, 0, 0)
            .is_ok());
    }
}
