VASM    = vasmsaffron_oldstyle
AR      = ar
VFLAGS  = -Felf -quiet

SRCS    = crt0.s putchar.s write.s
OBJS    = $(SRCS:.s=.o)
LIB     = libsaffron.a

.PHONY: all clean

all: $(LIB)

$(LIB): $(OBJS)
	$(AR) rcs $@ $^

%.o: %.s
	$(VASM) $(VFLAGS) -o $@ $<

clean:
	rm -f $(OBJS) $(LIB)
