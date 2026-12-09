#!/bin/bash

clean_cpu_external_project() {
    local build_dir="$1" project="$2"
    rm -rf -- "${build_dir}/${project}-prefix" "${build_dir}/CMakeFiles/${project}.dir"
}

prepare_cpu_openssl_cache() {
    local build_dir="$1"
    local openssl_dir="${build_dir}/thirdparty_install/openssl"
    local ssl_library="${openssl_dir}/lib/libssl.so"
    local library_type

    clean_cpu_external_project "$build_dir" openssl_external
    if [[ ! -d "$openssl_dir" ]]; then
        return 0
    fi

    # OpenSSL installs libssl.so as a symlink to the versioned shared object.
    if [[ -f "$ssl_library" ]] &&
       library_type=$(LC_ALL=C file -bL -- "$ssl_library") &&
       [[ "$library_type" == 'ELF 64-bit LSB shared object, x86-64,'* ]]; then
        return 0
    fi

    echo "Removing invalid x86_64 OpenSSL from CPU build cache: ${ssl_library}"
    rm -rf -- "$openssl_dir"
    clean_cpu_external_project "$build_dir" curl_external
    clean_cpu_external_project "$build_dir" event_external
}
