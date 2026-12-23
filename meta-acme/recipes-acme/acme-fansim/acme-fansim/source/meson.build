project(
    'acme-fansim',
    'cpp',
    version: '1.0',
    meson_version: '>=1.1.1',
    default_options: ['cpp_std=c++23', 'warning_level=3'],
)

inc = include_directories('src')

if get_option('daemon').allowed()
    boost_args = ['-DBOOST_ASIO_NO_DEPRECATED', '-DBOOST_ASIO_DISABLE_THREADS']
    executable(
        'acme-fansim',
        'src/main.cpp',
        cpp_args: boost_args,
        include_directories: inc,
        dependencies: [dependency('sdbusplus'), dependency('libsystemd')],
        install: true,
    )
    install_data(
        'xyz.openbmc_project.AcmeFanSim.service',
        install_dir: dependency('systemd').get_variable('systemdsystemunitdir'),
    )
endif

if get_option('tests').allowed()
    test(
        'fan_model',
        executable(
            'fan_model_test',
            'test/fan_model_test.cpp',
            include_directories: inc,
            dependencies: dependency('gtest_main'),
        ),
    )
endif
