# Run with run-lab-persistence.py after make tests/hyrule-test.
include Makefile
CHECKS := -fsanitize=undefined -fno-sanitize-recover=all
ANDROID_HOST := $(CFLAGS) $(CHECKS) -D__ANDROID__ -DSDL_MAIN_HANDLED

.PHONY: lab-persistence
lab-persistence: tests/main-under-test.o $(filter-out src/main.o src/assets.o hd2d/figures.o,$(OBJS))
	$(CC) -c $(ANDROID_HOST) android/app/src/main/cpp/bootstrap.c -o "$(OUT)/bootstrap.o"
	$(CC) -c $(ANDROID_HOST) src/assets.c -o "$(OUT)/assets.o"
	$(CC) -c $(CFLAGS) $(CHECKS) -DPOCKET_HYRULE_ANDROID_FIGURES=1 hd2d/figures.c -o "$(OUT)/figures.o"
	$(CC) -c $(CFLAGS) $(CHECKS) -DLAB_ROOT='"$(OUT)/files"' android/tests/test-lab-persistence.c -o "$(OUT)/test.o"
	$(CXX) "$(OUT)/test.o" "$(OUT)/bootstrap.o" "$(OUT)/assets.o" "$(OUT)/figures.o" $^ -o "$(OUT)/probe" $(CHECKS) $(LDFLAGS) $(SDLFLAGS)
