APPS=calculator notes clock torch level
ARMCC=aarch64-linux-gnu-gcc
UI=../ui
ARMFLAGS=-O2 -I$(UI) -Isdk -DLV_CONF_INCLUDE_SIMPLE -ffunction-sections -fdata-sections -Wall -Wno-unused-function
HOSTFLAGS=-O1 -g -I$(UI)/host -I$(UI) -Isdk -DLV_CONF_INCLUDE_SIMPLE -DLV_USE_LINUX_FBDEV=0 -DAIOS_PREVIEW -Wall -Wno-unused-function
all: $(addprefix out/,$(APPS))
host: $(addprefix host/,$(APPS))
out/%: src/%.c sdk/aios_app.c sdk/aios_app.h
	@mkdir -p out; $(ARMCC) $(ARMFLAGS) -static -pthread -Wl,--gc-sections -s -o $@ src/$*.c sdk/aios_app.c liblvgl-arm.a -lm
host/%: src/%.c sdk/aios_app.c sdk/aios_app.h
	@mkdir -p host; gcc $(HOSTFLAGS) -o $@ src/$*.c sdk/aios_app.c liblvgl-host.a -lm -lpthread
