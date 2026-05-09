use libc::{c_int, c_void};
use std::ffi::CString;
use std::mem::size_of;
use std::ptr;
use std::sync::atomic::{fence, AtomicBool, Ordering};
use std::thread;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

#[allow(dead_code, non_camel_case_types, non_snake_case, non_upper_case_globals)]
mod shm_abi {
    include!(concat!(env!("OUT_DIR"), "/shm_abi_bindings.rs"));
    include!(concat!(env!("OUT_DIR"), "/shm_abi_constants.rs"));
    include!(concat!(env!("OUT_DIR"), "/messages_constants.rs"));
}

use shm_abi::*;

static STOP_REQUESTED: AtomicBool = AtomicBool::new(false);
const OPEN_RETRY_INTERVAL: Duration = Duration::from_secs(1);
const WRITE_INTERVAL: Duration = Duration::from_secs(10);

struct SharedRegion {
    shm_fd: c_int,
    semaphore: *mut libc::sem_t,
    mapped_payload: *mut BassSynthBootstrapTextPayload,
}

impl Drop for SharedRegion {
    fn drop(&mut self) {
        unsafe {
            libc::munmap(
                self.mapped_payload.cast::<c_void>(),
                size_of::<BassSynthBootstrapTextPayload>(),
            );
            libc::close(self.shm_fd);
            libc::sem_close(self.semaphore);
        }
    }
}

extern "C" fn handle_signal(_: c_int) {
    STOP_REQUESTED.store(true, Ordering::Relaxed);
}

fn install_signal_handlers() -> Result<(), String> {
    unsafe {
        let mut action: libc::sigaction = std::mem::zeroed();
        action.sa_sigaction = handle_signal as *const () as usize;
        action.sa_flags = 0;
        if libc::sigemptyset(&mut action.sa_mask) != 0 {
            return Err("sigemptyset failed".to_string());
        }
        if libc::sigaction(libc::SIGINT, &action, ptr::null_mut()) != 0 {
            return Err("sigaction(SIGINT) failed".to_string());
        }
        if libc::sigaction(libc::SIGTERM, &action, ptr::null_mut()) != 0 {
            return Err("sigaction(SIGTERM) failed".to_string());
        }
    }
    Ok(())
}

fn make_c_string(value: &str) -> Result<CString, String> {
    CString::new(value).map_err(|_| format!("invalid C string: {value}"))
}

fn open_shared_region() -> Result<SharedRegion, String> {
    let shm_name = make_c_string(BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME)?;
    let semaphore_name = make_c_string(BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME)?;

    unsafe {
        let shm_fd = libc::shm_open(shm_name.as_ptr(), libc::O_RDWR, 0);
        if shm_fd < 0 {
            return Err(format!("shm_open failed: {}", std::io::Error::last_os_error()));
        }

        let semaphore = libc::sem_open(semaphore_name.as_ptr(), 0);
        if semaphore == libc::SEM_FAILED {
            let error = std::io::Error::last_os_error();
            libc::close(shm_fd);
            return Err(format!("sem_open failed: {error}"));
        }

        let mapping = libc::mmap(
            ptr::null_mut(),
            size_of::<BassSynthBootstrapTextPayload>(),
            libc::PROT_READ | libc::PROT_WRITE,
            libc::MAP_SHARED,
            shm_fd,
            0,
        );
        if mapping == libc::MAP_FAILED {
            let error = std::io::Error::last_os_error();
            libc::sem_close(semaphore);
            libc::close(shm_fd);
            return Err(format!("mmap failed: {error}"));
        }

        Ok(SharedRegion {
            shm_fd,
            semaphore,
            mapped_payload: mapping.cast::<BassSynthBootstrapTextPayload>(),
        })
    }
}

fn open_shared_region_with_retry() -> Result<SharedRegion, String> {
    loop {
        match open_shared_region() {
            Ok(region) => return Ok(region),
            Err(error) => {
                if STOP_REQUESTED.load(Ordering::Relaxed) {
                    return Err("stop requested while waiting for shared-memory bootstrap objects".to_string());
                }
                eprintln!("Waiting for shared-memory bootstrap objects: {error}");
                thread::sleep(OPEN_RETRY_INTERVAL);
            }
        }
    }
}

fn monotonic_time_ns() -> Result<i64, String> {
    unsafe {
        let mut ts: libc::timespec = std::mem::zeroed();
        if libc::clock_gettime(libc::CLOCK_MONOTONIC, &mut ts) != 0 {
            return Err(format!("clock_gettime failed: {}", std::io::Error::last_os_error()));
        }
        Ok((ts.tv_sec as i64)
            .saturating_mul(1_000_000_000)
            .saturating_add(ts.tv_nsec as i64))
    }
}

fn wall_clock_time_ns() -> Result<i64, String> {
    let duration = SystemTime::now()
        .duration_since(UNIX_EPOCH)
        .map_err(|error| format!("system clock before UNIX_EPOCH: {error}"))?;
    i64::try_from(duration.as_nanos()).map_err(|_| "wall-clock timestamp overflowed i64".to_string())
}

fn build_payload(counter: u64) -> Result<BassSynthBootstrapTextPayload, String> {
    let message_text = format!("hello from rust writer #{counter}");
    let message_bytes = message_text.as_bytes();
    if message_bytes.len() > BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY as usize {
        return Err(format!(
            "message length {} exceeds capacity {}",
            message_bytes.len(),
            BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY
        ));
    }

    let mut payload: BassSynthBootstrapTextPayload = unsafe { std::mem::zeroed() };
    payload.header.magic = BASS_SYNTH_SHM_ABI_MAGIC as u32;
    payload.header.abi_version = BASS_SYNTH_SHM_ABI_VERSION as u16;
    payload.header.message_length = message_bytes.len() as u16;
    payload.header.sequence = counter;
    payload.timestamps.wall_clock_unix_ns = wall_clock_time_ns()?;
    payload.timestamps.monotonic_ns = monotonic_time_ns()?;

    unsafe {
        ptr::copy_nonoverlapping(
            message_bytes.as_ptr(),
            payload.message.as_mut_ptr().cast::<u8>(),
            message_bytes.len(),
        );
    }
    Ok(payload)
}

fn payload_message_bytes(payload: &BassSynthBootstrapTextPayload) -> &[u8] {
    unsafe {
        std::slice::from_raw_parts(
            payload.message.as_ptr().cast::<u8>(),
            payload.header.message_length as usize,
        )
    }
}

fn write_payload(shared_region: &SharedRegion, payload: &BassSynthBootstrapTextPayload) -> Result<(), String> {
    unsafe {
        ptr::write(shared_region.mapped_payload, *payload);
        fence(Ordering::Release);
        if libc::sem_post(shared_region.semaphore) != 0 {
            return Err(format!("sem_post failed: {}", std::io::Error::last_os_error()));
        }
    }
    Ok(())
}

fn sleep_with_stop(duration: Duration) {
    let deadline = std::time::Instant::now() + duration;
    while !STOP_REQUESTED.load(Ordering::Relaxed) {
        let now = std::time::Instant::now();
        if now >= deadline {
            break;
        }
        let remaining = deadline.saturating_duration_since(now);
        thread::sleep(remaining.min(Duration::from_millis(200)));
    }
}

fn run() -> Result<(), String> {
    install_signal_handlers()?;
    let shared_region = open_shared_region_with_retry()?;
    eprintln!(
        "Writing shared-memory payloads to {} via {}",
        BASS_SYNTH_BOOTSTRAP_SHM_OBJECT_NAME, BASS_SYNTH_BOOTSTRAP_SEMAPHORE_NAME
    );

    let mut counter = 0_u64;
    while !STOP_REQUESTED.load(Ordering::Relaxed) {
        let payload = build_payload(counter)?;
        write_payload(&shared_region, &payload)?;
        println!(
            "Wrote payload counter={} wall_ns={} monotonic_ns={} message={}",
            payload.header.sequence,
            payload.timestamps.wall_clock_unix_ns,
            payload.timestamps.monotonic_ns,
            String::from_utf8_lossy(payload_message_bytes(&payload))
        );
        counter = counter.wrapping_add(1);
        sleep_with_stop(WRITE_INTERVAL);
    }

    Ok(())
}

fn main() {
    if let Err(error) = run() {
        eprintln!("{error}");
        std::process::exit(1);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    use std::mem::{align_of, size_of, MaybeUninit};
    use std::ptr::addr_of;

    #[test]
    fn bootstrap_payload_layout_matches_contract() {
        assert_eq!(size_of::<BassSynthShmHeader>(), 16);
        assert_eq!(size_of::<BassSynthShmTimestamps>(), 16);
        assert_eq!(
            size_of::<BassSynthBootstrapTextPayload>(),
            BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE as usize
        );
        assert_eq!(align_of::<BassSynthBootstrapTextPayload>(), 8);

        let payload = MaybeUninit::<BassSynthBootstrapTextPayload>::uninit();
        let base = payload.as_ptr() as usize;
        unsafe {
            assert_eq!(addr_of!((*payload.as_ptr()).header) as usize - base, 0);
            assert_eq!(addr_of!((*payload.as_ptr()).timestamps) as usize - base, 16);
            assert_eq!(addr_of!((*payload.as_ptr()).message) as usize - base, 32);
        }
    }

    #[test]
    fn shared_region_layout_matches_contract() {
        assert_eq!(size_of::<BassSynthModSlot>(), 8);
        assert_eq!(size_of::<BassSynthLfoConfig>(), 12);
        assert_eq!(size_of::<BassSynthEffectsConfig>(), 88);
        assert_eq!(size_of::<BassSynthPatch>(), 288);
        assert_eq!(size_of::<BassSynthPatchBank>(), 36868);
        assert_eq!(size_of::<BassSynthConfig>(), 320);
        assert_eq!(size_of::<BassSynthSharedRegionHeader>(), 24);
        assert_eq!(size_of::<BassSynthSharedState>(), 48);
        assert_eq!(size_of::<BassSynthSharedRegion>(), 37264);
        assert_eq!(size_of::<BassSynthCommandMessage>(), 32);
        assert_eq!(size_of::<BassSynthEventMessage>(), 32);

        let region = MaybeUninit::<BassSynthSharedRegion>::uninit();
        let base = region.as_ptr() as usize;
        unsafe {
            assert_eq!(addr_of!((*region.as_ptr()).header) as usize - base, 0);
            assert_eq!(addr_of!((*region.as_ptr()).state) as usize - base, 24);
            assert_eq!(addr_of!((*region.as_ptr()).config) as usize - base, 72);
            assert_eq!(addr_of!((*region.as_ptr()).patch_bank) as usize - base, 392);
        }
    }

    #[test]
    fn generated_constants_match_expected_values() {
        assert_eq!(BASS_SYNTH_SHM_ABI_VERSION, 2);
        assert_eq!(BASS_SYNTH_MAX_PATCHES, 128);
        assert_eq!(BASS_SYNTH_BOOTSTRAP_MESSAGE_CAPACITY, 96);
        assert_eq!(BASS_SYNTH_BOOTSTRAP_TEXT_PAYLOAD_SIZE, 128);
        assert!(BASS_SYNTH_EVENT_PRIORITY_CRITICAL > BASS_SYNTH_EVENT_PRIORITY_NORMAL);
        assert_eq!(Global, 0);
        assert_eq!(PatchControl, 16);
        assert_eq!(LoadPatch, 34);
        assert_eq!(GLIDE_ALWAYS, 2);
        assert_eq!(MOD_LFO, 3);
        assert_eq!(synth_message_id(PatchControl, LoadPatch), 0x2210);
    }
}
