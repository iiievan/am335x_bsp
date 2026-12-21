#include "regs/CONTROL_MODULE.hpp"

namespace REGS
{  
    namespace CONTROL_MODULE
    {                      
        namespace
        {
            void configure_i2c_pad(volatile conf_module_pin_reg_t& pad, e_PINMODE mode) noexcept
            {
                pad.b.putypesel = PULL_UP;
                pad.b.puden = PULL_ENABLED;
                pad.b.rxactive = INPUT_ENABLE;
                pad.b.slewctrl = SLOW;
                pad.b.mode = mode;
            }
        }

        void AM335x_CTRL_MODULE_Type::I2C0_pin_mux_setup()
        {
            configure_i2c_pad(conf_i2c0_sda, PINMODE_0);
            configure_i2c_pad(conf_i2c0_scl, PINMODE_0);
        }

        void AM335x_CTRL_MODULE_Type::I2C1_pin_mux_setup()
        {
            configure_i2c_pad(conf_spi0_d1, PINMODE_2);  // SDA, P9.18
            configure_i2c_pad(conf_spi0_cs0, PINMODE_2); // SCL, P9.17
        }

        void AM335x_CTRL_MODULE_Type::I2C2_pin_mux_setup()
        {
            configure_i2c_pad(conf_uart1_ctsn, PINMODE_3); // SDA, P9.20
            configure_i2c_pad(conf_uart1_rtsn, PINMODE_3); // SCL, P9.19
        }


        void AM335x_CTRL_MODULE_Type::SPI1_repliclay_pin_mux_setup()
        {
            // RepliClay v1.0 SPI1 routing (leaves P9.25 END_STOP_X_1 and P9.28 END_STOP_Y_2 untouched):
            //   P9.31 (mcasp0_aclkx)         -> Mode 3: spi1_sclk (RXACTIVE=1 required by AM335x McSPI)
            //   P9.30 (mcasp0_axr0)          -> Mode 3: spi1_d1   (MOSI -> DD12 SER)
            //   P9.42 (ecap0_in_pwm0_out)    -> Mode 2: spi1_cs1  (LATCH/RCLK -> all 5x 595 pin 12)
            conf_mcasp0_aclkx.b.puden = PULL_DISABLED;
            conf_mcasp0_aclkx.b.rxactive = INPUT_ENABLE;
            conf_mcasp0_aclkx.b.slewctrl = FAST;
            conf_mcasp0_aclkx.b.mode = PINMODE_3;

            conf_mcasp0_axr0.b.puden = PULL_DISABLED;
            conf_mcasp0_axr0.b.rxactive = INPUT_DISABLE;
            conf_mcasp0_axr0.b.slewctrl = FAST;
            conf_mcasp0_axr0.b.mode = PINMODE_3;

            conf_ecap0_in_pwm0_out.b.puden = PULL_DISABLED;
            conf_ecap0_in_pwm0_out.b.rxactive = INPUT_DISABLE;
            conf_ecap0_in_pwm0_out.b.slewctrl = FAST;
            conf_ecap0_in_pwm0_out.b.mode = PINMODE_2;
        }

        void  AM335x_CTRL_MODULE_Type::UART0_pin_mux_setup()
        {
           /** RXD **/
           conf_uart0_rxd.b.putypesel = PULL_UP;
           conf_uart0_rxd.b.rxactive = INPUT_ENABLE;
            
           /** TXD **/
           conf_uart0_txd.b.putypesel = PULL_UP;
        }

    }   //namespace CONTROL_MODULE
    
}   //namespace REGS

