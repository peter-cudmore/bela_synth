#[allow(
    dead_code,
    non_camel_case_types,
    non_snake_case,
    non_upper_case_globals
)]
mod shm_abi {
    include!(concat!(env!("OUT_DIR"), "/shm_abi_bindings.rs"));
    include!(concat!(env!("OUT_DIR"), "/shm_abi_constants.rs"));
    include!(concat!(env!("OUT_DIR"), "/messages_constants.rs"));
}

pub(crate) use shm_abi::*;
