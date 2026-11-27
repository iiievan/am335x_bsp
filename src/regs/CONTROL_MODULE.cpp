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

