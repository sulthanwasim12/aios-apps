APPS=calculator notes clock torch level weather music recorder compass files qrcode camera calendar
NETAPPS=weather
AUDIOAPPS=music recorder
MA=/root/dl/mbedtls-arm
MH=/root/dl/mbedtls
TA=../vendor/src/tinyalsa
ARMCC=aarch64-linux-gnu-gcc
UI=../ui
ARMFLAGS=-O2 -I$(UI) -Isdk -DLV_CONF_INCLUDE_SIMPLE -ffunction-sections -fdata-sections -Wall -Wno-unused-function
HOSTFLAGS=-O1 -g -I$(UI)/host -I$(UI) -Isdk -DLV_CONF_INCLUDE_SIMPLE -DLV_USE_LINUX_FBDEV=0 -DAIOS_PREVIEW -Wall -Wno-unused-function
all: $(addprefix out/,$(APPS))
host: $(addprefix host/,$(APPS))
QR=sdk
XA=$(if $(filter $*,qrcode),-I$(QR) $(QR)/qrcodegen.c) $(if $(filter $*,$(NETAPPS)),-I$(MA)/include sdk/aios_net.c $(MA)/library/libmbedtls.a $(MA)/library/libmbedx509.a $(MA)/library/libmbedcrypto.a) $(if $(filter $*,$(AUDIOAPPS)),-I$(TA)/include libtinyalsa-arm.a)
XH=$(if $(filter $*,qrcode),-I$(QR) $(QR)/qrcodegen.c) $(if $(filter $*,$(NETAPPS)),-I$(MH)/include -DAIOS_CA=\"/etc/ssl/certs/ca-certificates.crt\" sdk/aios_net.c $(MH)/library/libmbedtls.a $(MH)/library/libmbedx509.a $(MH)/library/libmbedcrypto.a) $(if $(filter $*,$(AUDIOAPPS)),-I$(TA)/include -DAIOS_NO_AUDIO)
out/%: src/%.c sdk/aios_app.c sdk/aios_app.h
	@mkdir -p out; $(ARMCC) $(ARMFLAGS) -static -pthread -Wl,--gc-sections -s -o $@ src/$*.c sdk/aios_app.c $(if $(filter $*,$(AUDIOAPPS)),sdk/aios_audio.c) $(XA) liblvgl-arm.a -lm
host/%: src/%.c sdk/aios_app.c sdk/aios_app.h
	@mkdir -p host; gcc $(HOSTFLAGS) -o $@ src/$*.c sdk/aios_app.c $(if $(filter $*,$(AUDIOAPPS)),sdk/aios_audio.c) $(XH) liblvgl-host.a -lm -lpthread
