### TM1637 display example

This example is similar to the [RMT controlled TM1637](../1rmttm1637) example,
but here we use the I2C peripheral controller instead of the RMT controller.

The advantage of using I2C vs. RMT is that the user code is simpler
(e.g., we do not need to set DIO and CLK on/off signals manually);
the drawback comes from the fact that the TM1637 communication protocol
is NOT standard I2C, only something very similar to I2C.
And because of this we have to allocate a whole I2C channel (out of 2)
exclusively to the TM1637 peripheral.

#### Hardware components

* X1: TM1637 display

#### Connections

```
ESP32.GPIO21 -- X1.DIO
ESP32.GPIO22 -- X1.CLK
ESP32.GND    -- X1.GND
ESP32.3V3    -- X1.VCC
```

