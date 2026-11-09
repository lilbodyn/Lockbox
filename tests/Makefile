CC ?= cc
.DEFAULT_GOAL := test
GCOV ?= gcov
PLATFORM := $(shell uname -s)-$(shell uname -m)
BUILD := build/$(PLATFORM)
COVERAGE := coverage/$(PLATFORM)
SOURCES := test_lockbox.c ../firmware/Sensors/mpu6050.c ../firmware/Sensors/analog.c ../firmware/Guard/guard.c ../firmware/Guard/commands.c
FLAGS := -std=c11 -Wall -Wextra -Werror -g -I../firmware/Sensors -I../firmware/Guard
COV_INCLUDES := -I$(abspath ../firmware/Sensors) -I$(abspath ../firmware/Guard)
ARCHIVE_SOURCES := test_archive.c ../firmware/Guard/archive.c ../firmware/Guard/releases.c ../firmware/Guard/guard.c ../firmware/Guard/commands.c ../firmware/Sensors/analog.c
SERIAL_SOURCES := test_serial.c ../firmware/Board/serial.c ../firmware/Guard/commands.c
BUS_SOURCES := test_bus_runtime.c $(BUILD)/board_io_host.c ../firmware/Sensors/mpu6050.c ../firmware/Sensors/analog.c ../firmware/Guard/guard.c
BUS_FLAGS := -Os -ffunction-sections -fdata-sections -DLB_TICK_HZ=1000 -DSTM32C031xx -DUSE_HAL_DRIVER -Ifakes-bus -I../firmware/Board -I../firmware/Core/Inc -isystem ../firmware/Drivers/STM32C0xx_HAL_Driver/Inc -isystem ../firmware/Drivers/CMSIS/Include -isystem ../firmware/Drivers/CMSIS/Device/ST/STM32C0xx/Include
.PHONY: test-bus-runtime
test-bus-runtime: $(BUILD)/test_bus_runtime
	./$(BUILD)/test_bus_runtime
$(BUILD)/board_io_host.c: ../firmware/Board/board_io.c prepare_board_io_host.py
	python3 prepare_board_io_host.py $@
$(BUILD)/test_bus_runtime: $(BUILD)/board_io_host.c test_bus_runtime.c $(wildcard fakes-bus/*.h) ../firmware/Board/runtime.c
	$(CC) $(FLAGS) $(BUS_FLAGS) $(BUS_EXTRA_FLAGS) $(BUS_SOURCES) -Wl,--gc-sections -o $@
.PHONY: test coverage coverage-release-phase sanitize
test: $(BUILD)/test_lockbox $(BUILD)/test_archive $(BUILD)/test_serial $(BUILD)/test_serial_rtos $(BUILD)/test_release_phase
	./$(BUILD)/test_lockbox
	./$(BUILD)/test_archive
	./$(BUILD)/test_serial
	./$(BUILD)/test_serial_rtos
	./$(BUILD)/test_release_phase
$(BUILD)/test_release_phase: test_release_phase.c ../firmware/Guard/releases.c ../firmware/Guard/releases.h
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) test_release_phase.c ../firmware/Guard/releases.c -o $@
$(BUILD)/test_serial_rtos: $(SERIAL_SOURCES) fakes/main.h ../firmware/Board/serial.h
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) -DLB_FREERTOS -Ifakes -I../firmware/Board $(SERIAL_SOURCES) -o $@
$(BUILD)/test_serial: $(SERIAL_SOURCES) fakes/main.h ../firmware/Board/serial.h
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) -Ifakes -I../firmware/Board $(SERIAL_SOURCES) -o $@
$(BUILD)/test_archive: $(ARCHIVE_SOURCES) $(wildcard ../firmware/Guard/*.h)
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) $(ARCHIVE_SOURCES) -o $@
$(BUILD)/test_lockbox: $(SOURCES) $(wildcard ../firmware/Sensors/*.h ../firmware/Guard/*.h)
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) $(SOURCES) -o $@
sanitize:
	mkdir -p $(BUILD)
	$(CC) $(FLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer $(SOURCES) -o $(BUILD)/sanitized
	./$(BUILD)/sanitized
	$(CC) $(FLAGS) -fsanitize=address,undefined -fno-omit-frame-pointer $(ARCHIVE_SOURCES) -o $(BUILD)/archive_sanitized
	./$(BUILD)/archive_sanitized
	$(CC) $(FLAGS) -Ifakes -I../firmware/Board -fsanitize=address,undefined -fno-omit-frame-pointer $(SERIAL_SOURCES) -o $(BUILD)/serial_sanitized
	./$(BUILD)/serial_sanitized
	$(CC) $(FLAGS) -DLB_FREERTOS -Ifakes -I../firmware/Board -fsanitize=address,undefined -fno-omit-frame-pointer $(SERIAL_SOURCES) -o $(BUILD)/serial_rtos_sanitized
	./$(BUILD)/serial_rtos_sanitized
coverage:
	mkdir -p $(COVERAGE)
	rm -f $(COVERAGE)/*.gcda $(COVERAGE)/*.gcno
	$(CC) $(COV_INCLUDES) $(FLAGS) --coverage $(abspath $(SOURCES)) -o $(COVERAGE)/test_lockbox
	./$(COVERAGE)/test_lockbox
	cd $(COVERAGE) && $(GCOV) -b -c *.gcno
	mkdir -p $(COVERAGE)/archive
	rm -f $(COVERAGE)/archive/*.gcda $(COVERAGE)/archive/*.gcno $(COVERAGE)/archive/*.gcov
	$(CC) $(COV_INCLUDES) $(FLAGS) --coverage $(abspath $(ARCHIVE_SOURCES)) -o $(COVERAGE)/archive/test_archive
	./$(COVERAGE)/archive/test_archive
	cd $(COVERAGE)/archive && $(GCOV) -b -c *.gcno
	$(MAKE) coverage-release-phase
coverage-release-phase:
	mkdir -p $(COVERAGE)/release-phase
	rm -f $(COVERAGE)/release-phase/*.gcda $(COVERAGE)/release-phase/*.gcno $(COVERAGE)/release-phase/*.gcov
	$(CC) $(COV_INCLUDES) $(FLAGS) --coverage $(abspath test_release_phase.c ../firmware/Guard/releases.c) -o $(COVERAGE)/release-phase/test_release_phase
	./$(COVERAGE)/release-phase/test_release_phase
	cd $(COVERAGE)/release-phase && $(GCOV) -b -c *.gcno
