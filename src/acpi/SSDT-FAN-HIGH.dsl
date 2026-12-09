DefinitionBlock ("", "SSDT", 2, "Z16HCK", "FANHIGH ", 0x00001000)
{
    External (_SB_.PCI0.LPC0.EC0_.HFSP, FieldUnitObj)

    Scope (\_SB)
    {
        Device (FANH)
        {
            Name (_HID, "Z16F0001")
            Method (_STA, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    Return (0x0F)
                }
                Return (Zero)
            }

            Method (_INI, 0, NotSerialized)
            {
                If (_OSI ("Darwin"))
                {
                    \_SB.PCI0.LPC0.EC0.HFSP = 0x07
                }
            }
        }
    }
}
