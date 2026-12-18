    _gsensor_dev_begin = .;
    PROVIDE(gsensor_dev_begin = .);
        *(.gsensor_dev)
    _gsensor_dev_end = .;
    PROVIDE(gsensor_dev_end = .);

    _lcd_device_begin = .;
    PROVIDE(lcd_device_begin = .);
        *(.lcd_device)
    _lcd_device_end = .;
    PROVIDE(lcd_device_end = .);

    _lcd_device_drive_begin = .;
    PROVIDE(lcd_device_drive_begin = .);
        *(.lcd_device_drive)
    _lcd_device_drive_end = .;
    PROVIDE(lcd_device_drive_end = .);
