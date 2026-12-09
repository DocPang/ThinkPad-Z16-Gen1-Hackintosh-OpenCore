.section __DATA,__const
.align 4

.globl _qca_rampatch_00130201_start
.globl _qca_rampatch_00130201_end
_qca_rampatch_00130201_start:
.incbin "AthrBT_0x00130201.dfu"
_qca_rampatch_00130201_end:

.align 4
.globl _qca_nvm_00130201_gf_start
.globl _qca_nvm_00130201_gf_end
_qca_nvm_00130201_gf_start:
.incbin "ramps_0x00130201_gf.dfu"
_qca_nvm_00130201_gf_end:

.align 4
.globl _qca_nvm_00130201_start
.globl _qca_nvm_00130201_end
_qca_nvm_00130201_start:
.incbin "ramps_0x00130201.dfu"
_qca_nvm_00130201_end:
