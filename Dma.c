/**
 * \author Mr.Nobody
 * \file Dma.c
 * \ingroup Dma
 * \brief Dma module common functionality
 *
 * STM32C0 has one Direct Memory Access (DMA) controller DMA1 with 3 channels
 * (STM32C011, C031), 5 channels (STM32C051, C071) or 7 channels (STM32C091,
 * C092). Peripheral request of the channel (\ref dma_PeriphReqId_t) is routed by
 * request multiplexer DMAMUX1, DMAMUX1 channel n - 1 serves DMA1 channel n
 * (clock of DMAMUX1 is enabled together with the DMA1 clock, RCC_PERIPH_DMA1).
 *
 * \note Interrupt vectors are shared: DMA1 channel 1 has its own vector, channels
 *       2 and 3 share one vector, channels 4 - 5 (4 - 7 on the 7 channel devices)
 *       share the vector with the DMAMUX1 interrupt. One handler per vector serves
 *       all channels of the vector, the vector is disabled by
 *       \ref Dma_Set_InterruptInactive only when no other channel of the vector
 *       has the interrupt active. DMAMUX1 overrun interrupts are not used
 *       (request generator and synchronization are not used by the module).
 *
 * \note Configuration registers of the channel are write protected by hardware
 *       while the channel is enabled. All configuration functions return error
 *       if the channel is enabled.
 *
 * \note The global flag GIFx is cleared only while the channel is disabled and the
 *       interrupt handler clears the specific flags (TCIFx, HTIFx, TEIFx) only
 *       (behavior of the STM32G4 module, errata ES0430 2.3.1). The STM32C0 errata
 *       sheet was not available - the same behavior is kept as the conservative
 *       one.
 */
/* ============================== INCLUDES ================================== */
#include <stddef.h>                         /* offsetof                       */
#include "Dma.h"                            /* Self include                   */
#include "Dma_Port.h"                       /* Own port file include          */
#include "Dma_Types.h"                      /* Module types definitions       */
#include "Stm32_dma.h"                      /* DMA Registers definitions      */
#include "Rcc_Port.h"                       /* RCC module functionality       */
#include "Nvic_Port.h"                      /* NVIC module functionality      */
#include "Stm32_dmamux.h"                   /* DMAMUX registers definitions   */
/* ========================== SYMBOLIC CONSTANTS ============================ */

/** Value of major version of SW module */
#define DMA_MAJOR_VERSION           ( 1u )

/** Value of minor version of SW module */
#define DMA_MINOR_VERSION           ( 0u )

/** Value of patch version of SW module */
#define DMA_PATCH_VERSION           ( 0u )

/** Maximum timeout used for waiting for register update verification */
#define DMA_TIMEOUT_RAW             ( 0x84FCB )

/** Distance of flags of consecutive channels in ISR / IFCR registers */
#define DMA_FLAG_CHANNEL_SHIFT      ( DMA_ISR_GIF2_Pos - DMA_ISR_GIF1_Pos )

/** Global flag of the channel (relative to channel 1 position in ISR / IFCR) */
#define DMA_FLAG_GI                 ( DMA_ISR_GIF1 )

/** Transfer error flag of the channel (relative to channel 1 position in ISR / IFCR) */
#define DMA_FLAG_TE                 ( DMA_ISR_TEIF1 )

/** Half transfer flag of the channel (relative to channel 1 position in ISR / IFCR) */
#define DMA_FLAG_HT                 ( DMA_ISR_HTIF1 )

/** Transfer complete flag of the channel (relative to channel 1 position in ISR / IFCR) */
#define DMA_FLAG_TC                 ( DMA_ISR_TCIF1 )

/** All flags of the channel - cleared only while the channel is disabled (GIFx is
 *  not cleared while the channel is active, see the file note) */
#define DMA_FLAG_ALL                ( DMA_FLAG_GI | DMA_FLAG_TE | DMA_FLAG_HT | DMA_FLAG_TC )

/** Interrupt enable bits of the channel in CCR register */
#define DMA_CHANNEL_IT_ALL          ( DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE )

/** Maximal DMAMUX1 request identification (DMAREQ_ID field) */
#define DMA_REQ_ID_MAX              ( DMAMUX_CxCR_DMAREQ_ID )

/** Distance of registers of consecutive DMAMUX1 channels */
#define DMA_MUX_CHANNEL_SIZE        ( DMAMUX1_Channel1_BASE - DMAMUX1_Channel0_BASE )

/** Bit of the channel in the interrupt mask of the DMA peripheral */
#define DMA_CHANNEL_BIT( channel )  ( 1u << (uint32_t)( channel ) )

/** Transfer direction field of CCR register (DIR and MEM2MEM, values of \ref dma_Direction_t) */
#define DMA_DIR_FIELD_MASK          ( DMA_CCR_DIR | DMA_CCR_MEM2MEM )

/** Transfer size field (PSIZE / MSIZE) of CCR register shifted to bit 0 (values of \ref dma_TransferSize_t) */
#define DMA_SIZE_FIELD_MASK         ( DMA_CCR_PSIZE_Msk >> DMA_CCR_PSIZE_Pos )

/** Value of a cleared bit of a register field */
#define DMA_BIT_CLEARED             ( 0u )

/** Vector, channels and handler of the vector DMA1_CHANNEL1 */
#define DMA_IRQ_1                   ( NVIC_PERIPH_IRQ_DMA1_CHANNEL1 )
#define DMA_ISR_1                   ( Dma_Dma1Channel1_IsrHandler )
#define DMA_MASK_1              ( DMA_CHANNEL_BIT( DMA_CHANNEL_1 ) )

/** Vector, channels and handler of the vector DMA1_CHANNEL2_3 */
#define DMA_IRQ_2_3                 ( NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3 )
#define DMA_ISR_2_3                 ( Dma_Dma1Channel2_3_IsrHandler )
#define DMA_MASK_2_3            ( DMA_CHANNEL_BIT( DMA_CHANNEL_2 ) | DMA_CHANNEL_BIT( DMA_CHANNEL_3 ) )

#if defined(DMA1_Channel6)
/** Vector shared by the DMAMUX1 and DMA1 channels 4 - 7 */
#define DMA_IRQ_4_UP              ( NVIC_PERIPH_IRQ_DMAMUX1_DMA1_CH4_5_6_7 )

/** Interrupt handler of the vector shared by the DMA1 channels 4 - 7 */
#define DMA_ISR_4_UP              ( Dma_Dma1Channel4_7_IsrHandler )

/** Channels served by the vector shared with the DMAMUX1 */
#define DMA_MASK_4_UP           ( DMA_CHANNEL_BIT( DMA_CHANNEL_4 ) | DMA_CHANNEL_BIT( DMA_CHANNEL_5 ) | \
                                      DMA_CHANNEL_BIT( DMA_CHANNEL_6 ) | DMA_CHANNEL_BIT( DMA_CHANNEL_7 ) )
#elif defined(DMA1_Channel4)
/** Vector shared by the DMAMUX1 and DMA1 channels 4 - 5 */
#define DMA_IRQ_4_UP              ( NVIC_PERIPH_IRQ_DMAMUX1_DMA1_CH4_5 )

/** Interrupt handler of the vector shared by the DMA1 channels 4 - 5 */
#define DMA_ISR_4_UP              ( Dma_Dma1Channel4_5_IsrHandler )

/** Channels served by the vector shared with the DMAMUX1 */
#define DMA_MASK_4_UP           ( DMA_CHANNEL_BIT( DMA_CHANNEL_4 ) | DMA_CHANNEL_BIT( DMA_CHANNEL_5 ) )
#else
/* Devices with 3 channels: vector NVIC_PERIPH_IRQ_DMAMUX1 serves no DMA1 channel */
#endif /* DMA1_Channel6 */

/* =============================== MACROS =================================== */

/** Channel registers of selected DMA peripheral and channel */
#define DMA_CHANNEL_REG( dmaBus, dmaChannel )   ( (DMA_Channel_TypeDef *)( (uintptr_t)DMA_PERIPH_REG( dmaBus ) + \
                                                      dma_ChannelRegOffsetLut[ dmaChannel ] ) )

/** Registers of the selected DMA peripheral */
#define DMA_PERIPH_REG( dmaBus )                ( dma_PeriphConf[ dmaBus ].DmaReg )

/** NVIC vector of the selected channel */
#define DMA_NVIC_IRQ( dmaBus, dmaChannel )      ( dma_PeriphConf[ dmaBus ].ChannelsConfig[ dmaChannel ].ChannelIrq )

/** Interrupt handler of the vector of the selected channel */
#define DMA_NVIC_ISR( dmaBus, dmaChannel )      ( dma_PeriphConf[ dmaBus ].ChannelsConfig[ dmaChannel ]. \
                                                  ChannelIsrHandler )

/** DMAMUX1 channel registers of selected DMA peripheral and channel */
#define DMA_MUX_CHANNEL_REG( dmaBus, dmaChannel ) ( (DMAMUX_Channel_TypeDef *)( DMAMUX1_Channel0_BASE + \
                                                  ( (uint32_t)( dmaChannel ) * DMA_MUX_CHANNEL_SIZE ) ) )

/* DMAMUX1 channel n - 1 serves DMA1 channel n, the last DMAMUX1 channel exists on every device (CMSIS register map) */
#if defined(DMA1_Channel7)
/** Index and base address of the last DMAMUX1 channel */
#define DMA_MUX_LAST_CHANNEL        ( 6u )
#define DMA_MUX_LAST_CHANNEL_BASE   ( DMAMUX1_Channel6_BASE )
#elif defined(DMA1_Channel5)
/** Index and base address of the last DMAMUX1 channel */
#define DMA_MUX_LAST_CHANNEL        ( 4u )
#define DMA_MUX_LAST_CHANNEL_BASE   ( DMAMUX1_Channel4_BASE )
#else
/** Index and base address of the last DMAMUX1 channel */
#define DMA_MUX_LAST_CHANNEL        ( 2u )
#define DMA_MUX_LAST_CHANNEL_BASE   ( DMAMUX1_Channel2_BASE )
#endif /* DMA1_Channel7 */

_Static_assert( DMA_MUX_LAST_CHANNEL_BASE == ( DMAMUX1_Channel0_BASE + ( DMA_MUX_LAST_CHANNEL * DMA_MUX_CHANNEL_SIZE ) ),
                "Dma: DMAMUX1 map" );

/* Values of the module enumerations are the CCR field values (field shifted to bit 0) */
_Static_assert( LL_DMA_PDATAALIGN_HALFWORD == ( (uint32_t)DMA_TRANSFER_SIZE_16BIT << DMA_CCR_PSIZE_Pos ),
                "Dma: peripheral transfer size field" );
_Static_assert( LL_DMA_PDATAALIGN_WORD == ( (uint32_t)DMA_TRANSFER_SIZE_32BIT << DMA_CCR_PSIZE_Pos ),
                "Dma: peripheral transfer size field" );
_Static_assert( LL_DMA_MDATAALIGN_WORD == ( (uint32_t)DMA_TRANSFER_SIZE_32BIT << DMA_CCR_MSIZE_Pos ),
                "Dma: memory transfer size field" );
_Static_assert( LL_DMA_PRIORITY_MEDIUM == ( (uint32_t)DMA_PRIORITY_MEDIUM << DMA_CCR_PL_Pos ),
                "Dma: priority field" );
_Static_assert( LL_DMA_PRIORITY_VERYHIGH == ( (uint32_t)DMA_PRIORITY_VERYHIGH << DMA_CCR_PL_Pos ),
                "Dma: priority field" );

/* ============================== TYPEDEFS ================================== */

/** \brief Interrupt Status Routine (ISR) prototype */
typedef void (*dma_IsrHandler_t)( void );

/** \brief Structure type used for storing Interrupt Status Routine (ISR) callback's */
typedef struct
{
    dma_IsrCallback_t TransferCompleteCallback; /**< Transfer complete callback */
    dma_IsrCallback_t HalfTransferCallback;     /**< Half transfer callback     */
    dma_IsrCallback_t TransferErrorCallback;    /**< Transfer error callback    */
}   dma_IsrCallbacks_t;

/** \brief Channels of a DMA peripheral as bit mask (\ref DMA_CHANNEL_BIT) */
typedef uint8_t dma_ChannelsMask_t;

/** \brief Structure type used for storing channels configuration (indexed by \ref dma_ChannelId_t) */
typedef struct
{
    nvic_PeriphIrqList_t ChannelIrq;        /**< Vector interrupt identification used by NVIC module   */
    dma_ChannelsMask_t   IrqChannelsMask;   /**< Channels (DMA_CHANNEL_BIT) served by the vector       */
    dma_IsrHandler_t     ChannelIsrHandler; /**< Interrupt Status Routine (ISR) handler of the vector  */
}   dma_ChannelsConfig_t;

/** \brief Registers of a channel written by the configuration functions - offset in the channel
 *         registers, \ref DMA_CH_REG_MUX - request multiplexer channel register of the channel */
typedef enum
{
    DMA_CH_REG_CCR   = offsetof( DMA_Channel_TypeDef, CCR   ), /**< Channel configuration register         */
    DMA_CH_REG_CNDTR = offsetof( DMA_Channel_TypeDef, CNDTR ), /**< Channel data count register            */
    DMA_CH_REG_CPAR  = offsetof( DMA_Channel_TypeDef, CPAR  ), /**< Channel peripheral address register    */
    DMA_CH_REG_CMAR  = offsetof( DMA_Channel_TypeDef, CMAR  ), /**< Channel memory address register        */
    DMA_CH_REG_MUX   = sizeof( DMA_Channel_TypeDef )           /**< DMAMUX1 channel configuration register */
}   dma_ChannelReg_t;

/** \brief Structure type used by DMA configuration array */
typedef struct
{
          dma_PeriphId_t        DmaPeriphId;          /**< DMA bus identification    */
          rcc_PeriphId_t        RccPeriphId;          /**< RCC bus identification    */
          DMA_TypeDef          *DmaReg;               /**< DMA bus register address  */
    const dma_ChannelsConfig_t * const ChannelsConfig; /**< DMA channels configuration */
    volatile dma_IsrCallbacks_t* const IsrCallbacks;  /**< ISR callback's array      */
}   dma_PeriphConfig_t;

/* ======================== FORWARD DECLARATIONS ============================ */

static uint32_t Dma_Get_Flags                ( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel );
static void     Dma_Clear_Flags              ( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, uint32_t flags );
static dma_RequestState_t Dma_Set_ClockActive( rcc_PeriphId_t rccPeriphId );
static uint32_t Dma_Get_ChannelEnableBit( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel );
static volatile uint32_t * Dma_Get_ChannelRegAddr( dma_PeriphId_t   dmaBus,
                                                   dma_ChannelId_t  dmaChannel,
                                                   dma_ChannelReg_t channelReg );
static dma_RequestState_t Dma_Write_RegField( volatile uint32_t * const regAddr,
                                              uint32_t                  fieldMask,
                                              uint32_t                  fieldVal );
static dma_RequestState_t Dma_Set_ChannelField( dma_PeriphId_t   dmaBus,
                                                dma_ChannelId_t  dmaChannel,
                                                dma_ChannelReg_t channelReg,
                                                uint32_t         fieldMask,
                                                uint32_t         fieldVal );
static dma_RequestState_t Dma_Get_ChannelField( dma_PeriphId_t   dmaBus,
                                                dma_ChannelId_t  dmaChannel,
                                                dma_ChannelReg_t channelReg,
                                                uint32_t         fieldMask,
                                                uint32_t * const fieldVal );
static dma_RequestState_t Dma_Set_ChannelIrq( dma_PeriphId_t  dmaBus,
                                              dma_ChannelId_t dmaChannel,
                                              uint32_t        irqBit,
                                              uint32_t        irqBitVal );
static dma_RequestState_t Dma_Set_TransferSize( dma_PeriphId_t     dmaBus,
                                                dma_ChannelId_t    dmaChannel,
                                                uint32_t           sizeFieldPos,
                                                dma_TransferSize_t transferSize );
static dma_RequestState_t Dma_Get_TransferSize( dma_PeriphId_t             dmaBus,
                                                dma_ChannelId_t            dmaChannel,
                                                uint32_t                   sizeFieldPos,
                                                dma_TransferSize_t * const transferSize );

static void Dma_GlobalIsrHandler( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel );

static void Dma_Dma1Channel1_IsrHandler( void );
static void Dma_Dma1Channel2_3_IsrHandler( void );
#if defined(DMA1_Channel6)
static void Dma_Dma1Channel4_7_IsrHandler( void );
#elif defined(DMA1_Channel4)
static void Dma_Dma1Channel4_5_IsrHandler( void );
#endif

/* ========================== EXPORTED VARIABLES ============================ */

/* =========================== LOCAL VARIABLES ============================== */

/** Offset of channel registers from DMA peripheral base address */
static const uint8_t                        dma_ChannelRegOffsetLut[ DMA_CHANNEL_CNT ] =
{
    (uint8_t)( DMA1_Channel1_BASE - DMA1_BASE ),
    (uint8_t)( DMA1_Channel2_BASE - DMA1_BASE ),
    (uint8_t)( DMA1_Channel3_BASE - DMA1_BASE ),
#if defined(DMA1_Channel4)
    (uint8_t)( DMA1_Channel4_BASE - DMA1_BASE ),
#endif
#if defined(DMA1_Channel5)
    (uint8_t)( DMA1_Channel5_BASE - DMA1_BASE ),
#endif
#if defined(DMA1_Channel6)
    (uint8_t)( DMA1_Channel6_BASE - DMA1_BASE ),
#endif
#if defined(DMA1_Channel7)
    (uint8_t)( DMA1_Channel7_BASE - DMA1_BASE ),
#endif
};

/** Interrupt callbacks of DMA1 channels (zero initialized - no callback) */
static volatile dma_IsrCallbacks_t          dma_Dma1IrqCallbacks[ DMA_CHANNEL_CNT ];

/** Channels of the DMA peripheral with the interrupt activated by \ref Dma_Set_InterruptActive (DMA_CHANNEL_BIT) */
static volatile uint32_t                    dma_IrqActiveMask[ DMA_PERIPH_CNT ];

/** Configuration of the channel (vector group: 1, 2_3 or 4_UP) */
#define DMA_CHANNEL_CFG( group )    { .ChannelIrq        = DMA_IRQ_##group,  \
                                      .IrqChannelsMask   = DMA_MASK_##group, \
                                      .ChannelIsrHandler = DMA_ISR_##group }

static const dma_ChannelsConfig_t           dma_Dma1IrqConfig[ DMA_CHANNEL_CNT ] =
{
    [DMA_CHANNEL_1] = DMA_CHANNEL_CFG( 1 ),
    [DMA_CHANNEL_2] = DMA_CHANNEL_CFG( 2_3 ),
    [DMA_CHANNEL_3] = DMA_CHANNEL_CFG( 2_3 ),
#if defined(DMA1_Channel4)
    [DMA_CHANNEL_4] = DMA_CHANNEL_CFG( 4_UP ),
#endif
#if defined(DMA1_Channel5)
    [DMA_CHANNEL_5] = DMA_CHANNEL_CFG( 4_UP ),
#endif
#if defined(DMA1_Channel6)
    [DMA_CHANNEL_6] = DMA_CHANNEL_CFG( 4_UP ),
#endif
#if defined(DMA1_Channel7)
    [DMA_CHANNEL_7] = DMA_CHANNEL_CFG( 4_UP ),
#endif
};

static const dma_PeriphConfig_t             dma_PeriphConf[ DMA_PERIPH_CNT ] =
{
    {
        .DmaPeriphId    = DMA_PERIPH_1,
        .DmaReg         = DMA1,
        .RccPeriphId    = RCC_PERIPH_DMA1,
        .ChannelsConfig = dma_Dma1IrqConfig,
        .IsrCallbacks   = dma_Dma1IrqCallbacks
    },
};

/* ========================= EXPORTED FUNCTIONS ============================= */

/**
 * \brief Returns module SW version
 *
 * \return Module SW version
 */
dma_ModuleVersion_t Dma_Get_ModuleVersion( void )
{
    dma_ModuleVersion_t retVersion;

    retVersion.Major = DMA_MAJOR_VERSION;
    retVersion.Minor = DMA_MINOR_VERSION;
    retVersion.Patch = DMA_PATCH_VERSION;

    return (retVersion);
}


/**
 * \brief Direct Memory Access (DMA) configuration structure default value initialization
 *
 * \param dmaConfig [out]: Pointer to DMA configuration structure.
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_DefaultConfig( dma_ConfigStruct_t * const dmaConfig )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( DMA_NULL_PTR != dmaConfig )
    {
        dmaConfig->DmaPeriphId         = DMA_PERIPH_1;
        dmaConfig->DmaChannel          = DMA_CHANNEL_1;
        dmaConfig->Direction           = DMA_DIR_PERIPH_TO_MEMORY;
        dmaConfig->TransferMode        = DMA_TRANSFER_MODE_NORMAL;
        dmaConfig->PeriphAddress       = 0u;
        dmaConfig->MemoryAddress       = 0u;
        dmaConfig->PeriphAddrIncrement = DMA_PERIPH_ADDR_STATIC;
        dmaConfig->MemoryAddrIncrement = DMA_MEMORY_ADDR_STATIC;
        dmaConfig->PeriphTransferSize  = DMA_TRANSFER_SIZE_8BIT;
        dmaConfig->MemoryTransferSize  = DMA_TRANSFER_SIZE_8BIT;
        dmaConfig->DataCount           = 0u;
        dmaConfig->PeripheralReqId     = DMA_REQ_MEM2MEM;
        dmaConfig->Priority            = DMA_PRIORITY_LOW;

        dmaConfig->TransferCompleteCallback = DMA_NULL_PTR;
        dmaConfig->HalfTransferCallback     = DMA_NULL_PTR;
        dmaConfig->TransferErrorCallback    = DMA_NULL_PTR;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Direct Memory Access (DMA) initialization function through
 *        configuration structure.
 *
 * Activates DMA1 clock (clocks also DMAMUX1), disables the channel
 * (configuration registers are write protected while the channel is enabled)
 * and configures it. Interrupt callbacks of the channel are replaced by
 * callbacks of the configuration (null pointer clears the callback).
 *
 * \param dmaConfig [in]: Configuration structure
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Init( dma_ConfigStruct_t * const dmaConfig )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_NULL_PTR    != dmaConfig              ) &&
        ( DMA_PERIPH_CNT  >  dmaConfig->DmaPeriphId ) &&
        ( DMA_CHANNEL_CNT >  dmaConfig->DmaChannel  )    )
    {
        /*------------- DMA peripheral and DMAMUX1 clock activation ----------*/
        retState = Dma_Set_ClockActive( dma_PeriphConf[ dmaConfig->DmaPeriphId ].RccPeriphId );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        /*-------------------- DMA configuration section ---------------------*/
        retState = Dma_Set_TransferInactive( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_PeripheralRequest( dmaConfig->DmaPeriphId,
                                              dmaConfig->DmaChannel,
                                              dmaConfig->PeripheralReqId );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_TransferMode( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->TransferMode );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_Direction( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->Direction );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_Priority( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->Priority );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_PeriphAddrIncrement( dmaConfig->DmaPeriphId,
                                                dmaConfig->DmaChannel,
                                                dmaConfig->PeriphAddrIncrement );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_MemoryAddrIncrement( dmaConfig->DmaPeriphId,
                                                dmaConfig->DmaChannel,
                                                dmaConfig->MemoryAddrIncrement );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_PeriphTransferSize( dmaConfig->DmaPeriphId,
                                               dmaConfig->DmaChannel,
                                               dmaConfig->PeriphTransferSize );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_MemoryTransferSize( dmaConfig->DmaPeriphId,
                                               dmaConfig->DmaChannel,
                                               dmaConfig->MemoryTransferSize );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_PeriphAddr( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->PeriphAddress );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_MemoryAddr( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->MemoryAddress );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_DataCount( dmaConfig->DmaPeriphId, dmaConfig->DmaChannel, dmaConfig->DataCount );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_TransferCompleteIsrHandler( dmaConfig->DmaPeriphId,
                                                       dmaConfig->DmaChannel,
                                                       dmaConfig->TransferCompleteCallback );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_HalfTransferIsrHandler( dmaConfig->DmaPeriphId,
                                                   dmaConfig->DmaChannel,
                                                   dmaConfig->HalfTransferCallback );
        if( DMA_REQUEST_OK != retState )
        {
            return ( retState );
        }
        else
        {
            /* Step succeeded, continue with the next one */
        }

        retState = Dma_Set_TransferErrorIsrHandler( dmaConfig->DmaPeriphId,
                                                    dmaConfig->DmaChannel,
                                                    dmaConfig->TransferErrorCallback );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Activates transfer of selected DMA channel
 *
 * All flags of the channel are cleared before the channel is enabled. Request
 * succeeds if the channel is enabled or the transfer has already completed
 * (short memory to memory transfer). Transfer error detected after the
 * channel enable is reported as error.
 *
 * \note Memory to memory direction cannot be used with the circular mode
 *       (RM0490) - such channel configuration is refused, the channel is not
 *       enabled.
 *
 * \param dmaBus         [in]: DMA peripheral ID
 * \param dmaChannel     [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    dma_RequestState_t retState  = DMA_REQUEST_ERROR;
    uint32_t           regValue  = 0u;
    uint32_t           flagValue = 0u;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        const uint32_t ccrValue = READ_REG( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR );

        if( ( DMA_CCR_MEM2MEM == ( ccrValue & DMA_CCR_MEM2MEM ) ) &&
            ( DMA_CCR_CIRC    == ( ccrValue & DMA_CCR_CIRC    ) )    )
        {
            /* Circular mode is not allowed in memory to memory direction */
            retState = DMA_REQUEST_ERROR;
        }
        else
        {
            retState = DMA_REQUEST_OK;
        }
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    if( DMA_REQUEST_OK == retState )
    {
        DMA_Channel_TypeDef * const channelReg = DMA_CHANNEL_REG( dmaBus, dmaChannel );

        Dma_Clear_Flags( dmaBus, dmaChannel, DMA_FLAG_ALL );

        SET_BIT( channelReg->CCR, DMA_CCR_EN );

        for( uint32_t iterationCnt = 0u; DMA_TIMEOUT_RAW > iterationCnt; iterationCnt ++ )
        {
            const uint32_t dataLength = READ_BIT( channelReg->CNDTR, DMA_CNDTR_NDT );

            regValue  = Dma_Get_ChannelEnableBit( dmaBus, dmaChannel );
            flagValue = Dma_Get_Flags( dmaBus, dmaChannel );

            if( 0u != ( DMA_FLAG_TE & flagValue ) )
            {
                /* Channel was disabled by hardware due to transfer error */
                retState = DMA_REQUEST_ERROR;
                break;
            }
            else if( ( 0u != regValue                    ) ||
                     ( 0u != ( DMA_FLAG_TC & flagValue ) ) ||
                     ( 0u == dataLength                  )    )
            {
                /* Channel is running or the transfer has already completed */
                retState = DMA_REQUEST_OK;
                break;
            }
            else
            {
                /* Channel has not yet been enabled, keep return state as error */
                retState = DMA_REQUEST_ERROR;
            }
        }
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief De-activates transfer of selected DMA channel
 *
 * Interrupts of the channel are masked while the channel is disabled, flags of
 * the aborted transfer are cleared after the channel is disabled. Callbacks are
 * not executed for aborted transfer.
 *
 * \param dmaBus         [in]: DMA peripheral ID
 * \param dmaChannel     [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    dma_RequestState_t  retState  = DMA_REQUEST_ERROR;
    uint32_t            regValue  = 0u;
    uint32_t            itEnabled = 0u;
    DMA_Channel_TypeDef *channelReg = DMA_NULL_PTR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        channelReg = DMA_CHANNEL_REG( dmaBus, dmaChannel );
        itEnabled  = READ_BIT( channelReg->CCR, DMA_CHANNEL_IT_ALL );

        CLEAR_BIT( channelReg->CCR, DMA_CHANNEL_IT_ALL );

        CLEAR_BIT( channelReg->CCR, DMA_CCR_EN );

        for( uint32_t iterationCnt = 0u; DMA_TIMEOUT_RAW > iterationCnt; iterationCnt ++ )
        {
            regValue = Dma_Get_ChannelEnableBit( dmaBus, dmaChannel );

            if( 0u == regValue )
            {
                retState = DMA_REQUEST_OK;
                break;
            }
            else
            {
                /* Current data transfer has not yet been finished, keep return state as error */
                retState = DMA_REQUEST_ERROR;
            }
        }

        if( DMA_REQUEST_OK == retState )
        {
            Dma_Clear_Flags( dmaBus, dmaChannel, DMA_FLAG_ALL );
        }
        else
        {
            /* Channel is still enabled, flags of the transfer are kept */
        }

        SET_BIT( channelReg->CCR, itEnabled );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer state of selected DMA channel
 *
 * \param dmaBus         [in]: DMA peripheral ID
 * \param dmaChannel     [in]: DMA channel ID
 * \param transferState [out]: Channel active/inactive state
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_TransferState( dma_PeriphId_t dmaBus,
                                          dma_ChannelId_t dmaChannel,
                                          dma_FunctionState_t * const transferState )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;
    uint32_t           regValue = 0u;

    if( ( DMA_PERIPH_CNT  >  dmaBus        ) &&
        ( DMA_CHANNEL_CNT >  dmaChannel    ) &&
        ( DMA_NULL_PTR    != transferState )    )
    {
        regValue = Dma_Get_ChannelEnableBit( dmaBus, dmaChannel );

        if( 0u != regValue )
        {
            *transferState = DMA_FUNCTION_ACTIVE;
        }
        else
        {
            *transferState = DMA_FUNCTION_INACTIVE;
        }

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Enables required channel for selected DMA peripheral
 *
 * Equivalent of \ref Dma_Set_TransferActive (channel enable starts transfer).
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_ChannelActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_TransferActive( dmaBus, dmaChannel ) );
}


/**
 * \brief Disables required channel for selected DMA peripheral
 *
 * Equivalent of \ref Dma_Set_TransferInactive.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_ChannelInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_TransferInactive( dmaBus, dmaChannel ) );
}


/**
 * \brief Reads activation status of required channel for selected DMA peripheral
 *
 * DMA channel can be activated / deactivated as needed. This function provides
 * ability to read this activation status.
 *
 * \param dmaBus        [in]: DMA peripheral ID
 * \param dmaChannel    [in]: DMA channel ID
 * \param channelState [out]: Activation status
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_ChannelState( dma_PeriphId_t dmaBus,
                                         dma_ChannelId_t dmaChannel,
                                         dma_FunctionState_t * const channelState )
{
    return ( Dma_Get_TransferState( dmaBus, dmaChannel, channelState ) );
}


/**
 * \brief Configures transfer direction of DMA channel.
 *
 * DMA channel can be configured in transferring multiple directions. It can
 * move data from peripheral to memory, from memory to peripheral and from
 * memory to memory.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param direction  [in]: Transfer direction configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_Direction( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, dma_Direction_t direction )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_DIR_PERIPH_TO_MEMORY == direction ) ||
        ( DMA_DIR_MEMORY_TO_PERIPH == direction ) ||
        ( DMA_DIR_MEMORY_TO_MEMORY == direction )    )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         DMA_DIR_FIELD_MASK,
                                         (uint32_t)direction );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer direction of DMA channel.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param direction  [out]: Transfer direction configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_Direction( dma_PeriphId_t dmaBus,
                                      dma_ChannelId_t dmaChannel,
                                      dma_Direction_t * const direction )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CCR, DMA_DIR_FIELD_MASK, &fieldVal );

    if( ( DMA_REQUEST_OK == retState  ) &&
        ( DMA_NULL_PTR   != direction )    )
    {
        *direction = (dma_Direction_t)fieldVal;
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures transfer mode of DMA channel.
 *
 * DMA channel can be configured in transferring multiple modes. It can
 * be stopped, after reaching target count of transfers, or it can start from
 * beginning of target location and fill target location again.
 *
 * \param dmaBus       [in]: DMA peripheral ID
 * \param dmaChannel   [in]: DMA channel ID
 * \param transferMode [in]: Transfer mode (normal or circular) configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferMode( dma_PeriphId_t dmaBus,
                                         dma_ChannelId_t dmaChannel,
                                         dma_TransferMode_t transferMode )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_TRANSFER_MODE_NORMAL   == transferMode ) ||
        ( DMA_TRANSFER_MODE_CIRCULAR == transferMode )    )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         DMA_CCR_CIRC,
                                         (uint32_t)transferMode );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer mode of DMA channel.
 *
 * DMA channel can be configured in transferring multiple modes. It can
 * be stopped, after reaching target count of transfers, or it can start from
 * beginning of target location and fill target location again.
 *
 * \param dmaBus        [in]: DMA peripheral ID
 * \param dmaChannel    [in]: DMA channel ID
 * \param transferMode [out]: Transfer mode (normal or circular) configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_TransferMode( dma_PeriphId_t dmaBus,
                                         dma_ChannelId_t dmaChannel,
                                         dma_TransferMode_t * const transferMode )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CCR, DMA_CCR_CIRC, &fieldVal );

    if( ( DMA_REQUEST_OK == retState     ) &&
        ( DMA_NULL_PTR   != transferMode )    )
    {
        *transferMode = (dma_TransferMode_t)fieldVal;
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures DMA peripheral address.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param periphAddr [in]: Address of peripheral used for data transfer
 *                         (source address in memory to memory direction)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_PeriphAddr( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, dma_PeriphAddr_t periphAddr )
{
    return ( Dma_Set_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CPAR, DMA_CPAR_PA, periphAddr ) );
}


/**
 * \brief Returns DMA peripheral address.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param periphAddr [out]: Address of peripheral used for data transfer
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_PeriphAddr( dma_PeriphId_t dmaBus,
                                       dma_ChannelId_t dmaChannel,
                                       dma_PeriphAddr_t * const periphAddr )
{
    return ( Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CPAR, DMA_CPAR_PA, periphAddr ) );
}


/**
 * \brief Configures DMA memory address.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param memoryAddr [in]: Memory address used for data transfer
 *                         (destination address in memory to memory direction)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_MemoryAddr( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, dma_MemoryAddr_t memoryAddr )
{
    return ( Dma_Set_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CMAR, DMA_CMAR_MA, memoryAddr ) );
}


/**
 * \brief Returns DMA memory address.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param memoryAddr [out]: Memory address used for data transfer
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_MemoryAddr( dma_PeriphId_t dmaBus,
                                       dma_ChannelId_t dmaChannel,
                                       dma_MemoryAddr_t * const memoryAddr )
{
    return ( Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CMAR, DMA_CMAR_MA, memoryAddr ) );
}


/**
 * \brief Configures DMA peripheral address increment.
 *
 * \param dmaBus        [in]: DMA peripheral ID
 * \param dmaChannel    [in]: DMA channel ID
 * \param periphAddrInc [in]: Peripheral address increment state
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_PeriphAddrIncrement( dma_PeriphId_t dmaBus,
                                                dma_ChannelId_t dmaChannel,
                                                dma_PeriphAddrInc_t periphAddrInc )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_ADDR_INCREMENT == periphAddrInc ) ||
        ( DMA_PERIPH_ADDR_STATIC    == periphAddrInc )    )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         DMA_CCR_PINC,
                                         (uint32_t)periphAddrInc );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns DMA peripheral address increment.
 *
 * \param dmaBus         [in]: DMA peripheral ID
 * \param dmaChannel     [in]: DMA channel ID
 * \param periphAddrInc [out]: Peripheral address increment state
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_PeriphAddrIncrement( dma_PeriphId_t dmaBus,
                                                dma_ChannelId_t dmaChannel,
                                                dma_PeriphAddrInc_t * const periphAddrInc )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CCR, DMA_CCR_PINC, &fieldVal );

    if( ( DMA_REQUEST_OK == retState      ) &&
        ( DMA_NULL_PTR   != periphAddrInc )    )
    {
        *periphAddrInc = (dma_PeriphAddrInc_t)fieldVal;
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures DMA memory address increment.
 *
 * \param dmaBus        [in]: DMA peripheral ID
 * \param dmaChannel    [in]: DMA channel ID
 * \param memoryAddrInc [in]: Memory address increment state
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_MemoryAddrIncrement( dma_PeriphId_t dmaBus,
                                                dma_ChannelId_t dmaChannel,
                                                dma_MemoryAddrInc_t memoryAddrInc )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_MEMORY_ADDR_INCREMENT == memoryAddrInc ) ||
        ( DMA_MEMORY_ADDR_STATIC    == memoryAddrInc )    )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         DMA_CCR_MINC,
                                         (uint32_t)memoryAddrInc );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns DMA memory address increment.
 *
 * \param dmaBus         [in]: DMA peripheral ID
 * \param dmaChannel     [in]: DMA channel ID
 * \param memoryAddrInc [out]: Memory address increment state
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_MemoryAddrIncrement( dma_PeriphId_t dmaBus,
                                                dma_ChannelId_t dmaChannel,
                                                dma_MemoryAddrInc_t * const memoryAddrInc )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CCR, DMA_CCR_MINC, &fieldVal );

    if( ( DMA_REQUEST_OK == retState      ) &&
        ( DMA_NULL_PTR   != memoryAddrInc )    )
    {
        *memoryAddrInc = (dma_MemoryAddrInc_t)fieldVal;
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures DMA peripheral transfer size.
 *
 * \param dmaBus             [in]: DMA peripheral ID
 * \param dmaChannel         [in]: DMA channel ID
 * \param periphTransferSize [in]: Peripheral transfer size.
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_PeriphTransferSize( dma_PeriphId_t dmaBus,
                                               dma_ChannelId_t dmaChannel,
                                               dma_TransferSize_t periphTransferSize )
{
    return ( Dma_Set_TransferSize( dmaBus, dmaChannel, DMA_CCR_PSIZE_Pos, periphTransferSize ) );
}


/**
 * \brief Returns DMA peripheral transfer size.
 *
 * \param dmaBus              [in]: DMA peripheral ID
 * \param dmaChannel          [in]: DMA channel ID
 * \param periphTransferSize [out]: Peripheral transfer size
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_PeriphTransferSize( dma_PeriphId_t dmaBus,
                                               dma_ChannelId_t dmaChannel,
                                               dma_TransferSize_t * const periphTransferSize )
{
    return ( Dma_Get_TransferSize( dmaBus, dmaChannel, DMA_CCR_PSIZE_Pos, periphTransferSize ) );
}


/**
 * \brief Configures DMA memory transfer size.
 *
 * \note Size different from the peripheral transfer size is handled by the
 *       channel (data packing / unpacking, RM0490).
 *
 * \param dmaBus             [in]: DMA peripheral ID
 * \param dmaChannel         [in]: DMA channel ID
 * \param memoryTransferSize [in]: Memory transfer size.
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_MemoryTransferSize( dma_PeriphId_t dmaBus,
                                               dma_ChannelId_t dmaChannel,
                                               dma_TransferSize_t memoryTransferSize )
{
    return ( Dma_Set_TransferSize( dmaBus, dmaChannel, DMA_CCR_MSIZE_Pos, memoryTransferSize ) );
}


/**
 * \brief Returns DMA memory transfer size.
 *
 * \param dmaBus              [in]: DMA peripheral ID
 * \param dmaChannel          [in]: DMA channel ID
 * \param memoryTransferSize [out]: Memory transfer size.
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_MemoryTransferSize( dma_PeriphId_t dmaBus,
                                               dma_ChannelId_t dmaChannel,
                                               dma_TransferSize_t * const memoryTransferSize )
{
    return ( Dma_Get_TransferSize( dmaBus, dmaChannel, DMA_CCR_MSIZE_Pos, memoryTransferSize ) );
}


/**
 * \brief Configures count of data to be transferred
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param dataCount  [in]: Count of data to be transferred (max \ref DMA_DATA_COUNT_MAX)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_DataCount( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, dma_DataCount_t dataCount )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( DMA_DATA_COUNT_MAX >= dataCount )
    {
        retState = Dma_Set_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CNDTR, DMA_CNDTR_NDT, dataCount );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns count of data to be transferred
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param dataCount [out]: Count of data to be transferred
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_DataCount( dma_PeriphId_t dmaBus,
                                      dma_ChannelId_t dmaChannel,
                                      dma_DataCount_t * const dataCount )
{
    return ( Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CNDTR, DMA_CNDTR_NDT, dataCount ) );
}


/**
 * \brief Configures DMA transfer trigger request ID (DMAMUX1 request routed to the channel)
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param requestId  [in]: Identification of peripheral triggering transfer request
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_PeripheralRequest( dma_PeriphId_t dmaBus,
                                              dma_ChannelId_t dmaChannel,
                                              dma_PeriphReqId_t requestId )
{
    dma_RequestState_t retState   = DMA_REQUEST_ERROR;
    const uint32_t     requestRaw = (uint32_t)requestId;

    if( DMA_REQ_ID_MAX >= requestRaw )
    {
        retState = Dma_Set_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_MUX, DMAMUX_CxCR_DMAREQ_ID, requestRaw );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns DMA transfer trigger request ID (DMAMUX1 request routed to the channel)
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param requestId  [out]: Identification of peripheral triggering transfer request
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_PeripheralRequest( dma_PeriphId_t dmaBus,
                                              dma_ChannelId_t dmaChannel,
                                              dma_PeriphReqId_t * const requestId )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_MUX, DMAMUX_CxCR_DMAREQ_ID, &fieldVal );

    if( ( DMA_REQUEST_OK == retState  ) &&
        ( DMA_NULL_PTR   != requestId )    )
    {
        *requestId = (dma_PeriphReqId_t)fieldVal;
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures channel priority
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param priority   [in]: Channel priority configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_Priority( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, dma_Priority_t priority )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( DMA_PRIORITY_CNT > priority )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         DMA_CCR_PL,
                                         ( (uint32_t)priority << DMA_CCR_PL_Pos ) );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns channel priority
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param priority  [out]: Channel priority configuration
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_Priority( dma_PeriphId_t dmaBus,
                                     dma_ChannelId_t dmaChannel,
                                     dma_Priority_t * const priority )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus, dmaChannel, DMA_CH_REG_CCR, DMA_CCR_PL, &fieldVal );

    if( ( DMA_REQUEST_OK == retState ) &&
        ( DMA_NULL_PTR   != priority )    )
    {
        /* All four values of the 2 bit field are valid priority levels */
        *priority = (dma_Priority_t)( fieldVal >> DMA_CCR_PL_Pos );
    }
    else
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}

/*------------------------- Interrupts functionality -------------------------*/

/**
 * \brief Activates Interrupt Requests (IRQ) and configures Interrupt Service
 *        Routine (ISR) for selected channel.
 *
 * The vector is shared by several channels (DMA1 channels 2 - 3, channels 4 - 5
 * or 4 - 7 with DMAMUX1). The handler of the vector serves all channels of the
 * vector, the priority of the vector is the NVIC default priority.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_InterruptActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    dma_RequestState_t  retState               = DMA_REQUEST_ERROR;
    nvic_RequestState_t nvicActivationState    = NVIC_REQUEST_ERROR;
    nvic_RequestState_t nvicHandlerConfigState = NVIC_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        nvicHandlerConfigState = Nvic_Set_PeriphIrq_Handler( DMA_NVIC_IRQ( dmaBus, dmaChannel ),
                                                             DMA_NVIC_ISR( dmaBus, dmaChannel ) );

        nvicActivationState = Nvic_Set_PeriphIrq_Active( DMA_NVIC_IRQ( dmaBus, dmaChannel ) );

        if( ( NVIC_REQUEST_OK != nvicActivationState    ) ||
            ( NVIC_REQUEST_OK != nvicHandlerConfigState )    )
        {
            retState  = DMA_REQUEST_ERROR;
        }
        else
        {
            dma_IrqActiveMask[ dmaBus ] |= DMA_CHANNEL_BIT( dmaChannel );

            retState  = DMA_REQUEST_OK;
        }
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief De-activates Interrupt Requests (IRQ) of selected channel.
 *
 * The vector is disabled only when no other channel of the vector has the
 * interrupt active (activated by \ref Dma_Set_InterruptActive).
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_InterruptInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    dma_RequestState_t  retState  = DMA_REQUEST_ERROR;
    nvic_RequestState_t nvicState = NVIC_REQUEST_OK;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        const uint32_t irqMask = dma_PeriphConf[ dmaBus ].ChannelsConfig[ dmaChannel ].IrqChannelsMask;

        dma_IrqActiveMask[ dmaBus ] &= ~DMA_CHANNEL_BIT( dmaChannel );

        if( 0u == ( dma_IrqActiveMask[ dmaBus ] & irqMask ) )
        {
            nvicState = Nvic_Set_PeriphIrq_Inactive( DMA_NVIC_IRQ( dmaBus, dmaChannel ) );
        }
        else
        {
            /* Vector is shared with other channel with active interrupt */
        }

        if( NVIC_REQUEST_OK != nvicState )
        {
            retState  = DMA_REQUEST_ERROR;
        }
        else
        {
            retState  = DMA_REQUEST_OK;
        }
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Enables transfer complete interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferCompleteIrqActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_TCIE, DMA_CCR_TCIE ) );
}


/**
 * \brief Disables transfer complete interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferCompleteIrqInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_TCIE, DMA_BIT_CLEARED ) );
}


/**
 * \brief Enables half transfer interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_HalfTransferIrqActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_HTIE, DMA_CCR_HTIE ) );
}


/**
 * \brief Disables half transfer interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_HalfTransferIrqInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_HTIE, DMA_BIT_CLEARED ) );
}


/**
 * \brief Enables transfer error interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferErrorIrqActive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_TEIE, DMA_CCR_TEIE ) );
}


/**
 * \brief Disables transfer error interrupt of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferErrorIrqInactive( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( Dma_Set_ChannelIrq( dmaBus, dmaChannel, DMA_CCR_TEIE, DMA_BIT_CLEARED ) );
}


/**
 * \brief Configures transfer complete callback of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param irqHandler [in]: Callback (null pointer disables the callback)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferCompleteIsrHandler( dma_PeriphId_t dmaBus,
                                                       dma_ChannelId_t dmaChannel,
                                                       dma_IsrCallback_t irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferCompleteCallback = irqHandler;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer complete callback of selected channel.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param irqHandler [out]: Callback
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_TransferCompleteIsrHandler( dma_PeriphId_t dmaBus,
                                                       dma_ChannelId_t dmaChannel,
                                                       dma_IsrCallback_t * const irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  >  dmaBus     ) &&
        ( DMA_CHANNEL_CNT >  dmaChannel ) &&
        ( DMA_NULL_PTR    != irqHandler )    )
    {
        *irqHandler = dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferCompleteCallback;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures half transfer callback of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param irqHandler [in]: Callback (null pointer disables the callback)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_HalfTransferIsrHandler( dma_PeriphId_t dmaBus,
                                                   dma_ChannelId_t dmaChannel,
                                                   dma_IsrCallback_t irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].HalfTransferCallback = irqHandler;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns half transfer callback of selected channel.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param irqHandler [out]: Callback
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_HalfTransferIsrHandler( dma_PeriphId_t dmaBus,
                                                   dma_ChannelId_t dmaChannel,
                                                   dma_IsrCallback_t * const irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  >  dmaBus     ) &&
        ( DMA_CHANNEL_CNT >  dmaChannel ) &&
        ( DMA_NULL_PTR    != irqHandler )    )
    {
        *irqHandler = dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].HalfTransferCallback;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures transfer error callback of selected channel.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param irqHandler [in]: Callback (null pointer disables the callback)
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Set_TransferErrorIsrHandler( dma_PeriphId_t dmaBus,
                                                    dma_ChannelId_t dmaChannel,
                                                    dma_IsrCallback_t irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferErrorCallback = irqHandler;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer error callback of selected channel.
 *
 * \param dmaBus      [in]: DMA peripheral ID
 * \param dmaChannel  [in]: DMA channel ID
 * \param irqHandler [out]: Callback
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
dma_RequestState_t Dma_Get_TransferErrorIsrHandler( dma_PeriphId_t dmaBus,
                                                    dma_ChannelId_t dmaChannel,
                                                    dma_IsrCallback_t * const irqHandler )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  >  dmaBus     ) &&
        ( DMA_CHANNEL_CNT >  dmaChannel ) &&
        ( DMA_NULL_PTR    != irqHandler )    )
    {
        *irqHandler = dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferErrorCallback;

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}

/* =========================== LOCAL FUNCTIONS ============================== */

/**
 * \brief Returns flags of selected channel aligned to channel 1 position
 *        (\ref DMA_FLAG_GI, \ref DMA_FLAG_TC, \ref DMA_FLAG_HT, \ref DMA_FLAG_TE)
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return Active flags of the channel
 */
static uint32_t Dma_Get_Flags( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    const uint32_t regValue = READ_REG( dma_PeriphConf[ dmaBus ].DmaReg->ISR );

    return ( ( regValue >> ( (uint32_t)dmaChannel * DMA_FLAG_CHANNEL_SHIFT ) ) & DMA_FLAG_ALL );
}


/**
 * \brief Returns channel enable bit of selected channel
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \return Non zero value if the channel is enabled
 */
static uint32_t Dma_Get_ChannelEnableBit( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    return ( READ_BIT( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR, DMA_CCR_EN ) );
}


/**
 * \brief Address of the configuration register of selected channel
 *
 * \param dmaBus     [in]: Valid DMA peripheral ID
 * \param dmaChannel [in]: Valid DMA channel ID
 * \param channelReg [in]: Register of the channel (DMA channel register or DMAMUX1 channel register)
 *
 * \return Address of the register
 */
static volatile uint32_t * Dma_Get_ChannelRegAddr( dma_PeriphId_t   dmaBus,
                                                   dma_ChannelId_t  dmaChannel,
                                                   dma_ChannelReg_t channelReg )
{
    uintptr_t regAddr = 0u;

    if( DMA_CH_REG_MUX == channelReg )
    {
        regAddr = (uintptr_t)&( DMA_MUX_CHANNEL_REG( dmaBus, dmaChannel )->CCR );
    }
    else
    {
        regAddr = (uintptr_t)DMA_CHANNEL_REG( dmaBus, dmaChannel ) + (uintptr_t)channelReg;
    }

    return ( (volatile uint32_t *)regAddr );
}


/**
 * \brief Writes the field of the register and verifies it by read-back
 *
 * \param regAddr   [in]: Address of the register
 * \param fieldMask [in]: Mask of the field in the register
 * \param fieldVal  [in]: Field value at the field position (only bits of the mask)
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Write_RegField( volatile uint32_t * const regAddr,
                                              uint32_t                  fieldMask,
                                              uint32_t                  fieldVal )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    MODIFY_REG( *regAddr, fieldMask, fieldVal );

    for( uint32_t iterationCnt = 0u; DMA_TIMEOUT_RAW > iterationCnt; iterationCnt ++ )
    {
        const uint32_t regValue = READ_BIT( *regAddr, fieldMask );

        if( fieldVal == regValue )
        {
            retState = DMA_REQUEST_OK;
            break;
        }
        else
        {
            /* Register has not yet been changed, keep return state as error */
            retState = DMA_REQUEST_ERROR;
        }
    }

    return ( retState );
}


/**
 * \brief Writes the configuration field of selected channel and verifies it by read-back
 *
 * Configuration registers of the channel (and its DMAMUX1 channel) are written
 * only while the channel is disabled.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param channelReg [in]: Register of the channel
 * \param fieldMask  [in]: Mask of the field in the register
 * \param fieldVal   [in]: Valid field value at the field position
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Set_ChannelField( dma_PeriphId_t   dmaBus,
                                                dma_ChannelId_t  dmaChannel,
                                                dma_ChannelReg_t channelReg,
                                                uint32_t         fieldMask,
                                                uint32_t         fieldVal )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        const uint32_t channelEnabled = Dma_Get_ChannelEnableBit( dmaBus, dmaChannel );

        if( 0u != channelEnabled )
        {
            /* Configuration is write protected while the channel is enabled */
            retState = DMA_REQUEST_ERROR;
        }
        else
        {
            volatile uint32_t * const regAddr = Dma_Get_ChannelRegAddr( dmaBus, dmaChannel, channelReg );

            retState = Dma_Write_RegField( regAddr, fieldMask, fieldVal );
        }
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Reads the configuration field of selected channel
 *
 * \param dmaBus     [in]:  DMA peripheral ID
 * \param dmaChannel [in]:  DMA channel ID
 * \param channelReg [in]:  Register of the channel
 * \param fieldMask  [in]:  Mask of the field in the register
 * \param fieldVal   [out]: Field value at the field position, not changed on error
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Get_ChannelField( dma_PeriphId_t   dmaBus,
                                                dma_ChannelId_t  dmaChannel,
                                                dma_ChannelReg_t channelReg,
                                                uint32_t         fieldMask,
                                                uint32_t * const fieldVal )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  >  dmaBus     ) &&
        ( DMA_CHANNEL_CNT >  dmaChannel ) &&
        ( DMA_NULL_PTR    != fieldVal   )    )
    {
        volatile uint32_t * const regAddr = Dma_Get_ChannelRegAddr( dmaBus, dmaChannel, channelReg );

        *fieldVal = READ_BIT( *regAddr, fieldMask );

        retState = DMA_REQUEST_OK;
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Enables / disables interrupt of selected channel and verifies it by read-back
 *
 * Interrupt enable bits can be changed also while the channel is enabled.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param irqBit     [in]: Interrupt enable bit in CCR register (TCIE, HTIE, TEIE)
 * \param irqBitVal  [in]: Bit value - irqBit enables, \ref DMA_BIT_CLEARED disables the interrupt
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Set_ChannelIrq( dma_PeriphId_t  dmaBus,
                                              dma_ChannelId_t dmaChannel,
                                              uint32_t        irqBit,
                                              uint32_t        irqBitVal )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( ( DMA_PERIPH_CNT  > dmaBus     ) &&
        ( DMA_CHANNEL_CNT > dmaChannel )    )
    {
        retState = Dma_Write_RegField( &( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR ), irqBit, irqBitVal );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Configures transfer size (PSIZE or MSIZE field) of selected channel
 *
 * \param dmaBus       [in]: DMA peripheral ID
 * \param dmaChannel   [in]: DMA channel ID
 * \param sizeFieldPos [in]: Position of the size field (DMA_CCR_PSIZE_Pos or DMA_CCR_MSIZE_Pos)
 * \param transferSize [in]: Transfer size
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Set_TransferSize( dma_PeriphId_t     dmaBus,
                                                dma_ChannelId_t    dmaChannel,
                                                uint32_t           sizeFieldPos,
                                                dma_TransferSize_t transferSize )
{
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    if( DMA_TRANSFER_SIZE_CNT > transferSize )
    {
        retState = Dma_Set_ChannelField( dmaBus,
                                         dmaChannel,
                                         DMA_CH_REG_CCR,
                                         ( DMA_SIZE_FIELD_MASK << sizeFieldPos ),
                                         ( (uint32_t)transferSize << sizeFieldPos ) );
    }
    else
    {
        retState = DMA_REQUEST_ERROR;
    }

    return ( retState );
}


/**
 * \brief Returns transfer size (PSIZE or MSIZE field) of selected channel
 *
 * Reserved field value is returned as \ref DMA_TRANSFER_SIZE_8BIT.
 *
 * \param dmaBus        [in]:  DMA peripheral ID
 * \param dmaChannel    [in]:  DMA channel ID
 * \param sizeFieldPos  [in]:  Position of the size field (DMA_CCR_PSIZE_Pos or DMA_CCR_MSIZE_Pos)
 * \param transferSize  [out]: Transfer size, not changed on error
 *
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Get_TransferSize( dma_PeriphId_t             dmaBus,
                                                dma_ChannelId_t            dmaChannel,
                                                uint32_t                   sizeFieldPos,
                                                dma_TransferSize_t * const transferSize )
{
    uint32_t           fieldVal = 0u;
    dma_RequestState_t retState = DMA_REQUEST_ERROR;

    retState = Dma_Get_ChannelField( dmaBus,
                                     dmaChannel,
                                     DMA_CH_REG_CCR,
                                     ( DMA_SIZE_FIELD_MASK << sizeFieldPos ),
                                     &fieldVal );
    fieldVal = fieldVal >> sizeFieldPos;

    if( ( DMA_REQUEST_OK != retState     ) ||
        ( DMA_NULL_PTR   == transferSize )    )
    {
        /* Incorrect DMA peripheral, channel or output - output is not changed */
        retState = DMA_REQUEST_ERROR;
    }
    else if( DMA_TRANSFER_SIZE_CNT > fieldVal )
    {
        *transferSize = (dma_TransferSize_t)fieldVal;
    }
    else
    {
        /* Reserved field value */
        *transferSize = DMA_TRANSFER_SIZE_8BIT;
    }

    return ( retState );
}


/**
 * \brief Clears flags of selected channel
 *
 * \note \ref DMA_FLAG_GI is not cleared while the channel is enabled (STM32G4
 *       errata 2.3.1 behavior kept, STM32C0 errata sheet not available) -
 *       callers clear it only after the channel was disabled.
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 * \param flags      [in]: Flags aligned to channel 1 position (\ref DMA_FLAG_ALL)
 */
static void Dma_Clear_Flags( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel, uint32_t flags )
{
    WRITE_REG( dma_PeriphConf[ dmaBus ].DmaReg->IFCR,
               ( flags & DMA_FLAG_ALL ) << ( (uint32_t)dmaChannel * DMA_FLAG_CHANNEL_SHIFT ) );
}


/**
 * \brief Activates clock of the peripheral (DMA1, includes DMAMUX1) if it is not active yet
 *
 * \param rccPeriphId [in]: RCC identification of the peripheral
 * \return State of request execution. Returns "OK" if request was success,
 *         otherwise return error.
 */
static dma_RequestState_t Dma_Set_ClockActive( rcc_PeriphId_t rccPeriphId )
{
    dma_RequestState_t  retState           = DMA_REQUEST_ERROR;
    rcc_FunctionState_t rccActivationState = RCC_FUNCTION_INACTIVE;
    rcc_RequestState_t  rccRequestState    = Rcc_Get_PeriphState( rccPeriphId, &rccActivationState );

    if( RCC_REQUEST_OK != rccRequestState )
    {
        retState = DMA_REQUEST_ERROR;
    }
    else if( RCC_FUNCTION_ACTIVE == rccActivationState )
    {
        /* No clock activation needed */
        retState = DMA_REQUEST_OK;
    }
    else
    {
        rccRequestState = Rcc_Set_PeriphActive( rccPeriphId );

        if( RCC_REQUEST_OK == rccRequestState )
        {
            retState = DMA_REQUEST_OK;
        }
        else
        {
            retState = DMA_REQUEST_ERROR;
        }
    }

    return ( retState );
}

/* =========================== INTERRUPT HANDLERS =========================== */

/**
 * \brief Common interrupt handler of DMA channels.
 *
 * Flag is cleared and callback executed only for interrupts enabled on the
 * channel. Half transfer is processed before transfer complete (both flags can
 * be active in one interrupt of short transfer). Global flag GIFx is not
 * cleared - the channel is active (see the file note).
 *
 * \param dmaBus     [in]: DMA peripheral ID
 * \param dmaChannel [in]: DMA channel ID
 */
static void Dma_GlobalIsrHandler( dma_PeriphId_t dmaBus, dma_ChannelId_t dmaChannel )
{
    uint32_t flagStatus = Dma_Get_Flags( dmaBus, dmaChannel );

    const uint32_t htIrqEnabled = READ_BIT( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR, DMA_CCR_HTIE );

    if( ( 0u != ( DMA_FLAG_HT & flagStatus ) ) &&
        ( 0u != htIrqEnabled                 )    )
    {
        Dma_Clear_Flags( dmaBus, dmaChannel, DMA_FLAG_HT );

        if( DMA_NULL_PTR != dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].HalfTransferCallback )
        {
            dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].HalfTransferCallback();
        }
        else
        {
            /* Interrupt callback is not configured */
        }
    }
    else
    {
        /* Interrupt is not enabled or the flag is not active */
    }

    const uint32_t tcIrqEnabled = READ_BIT( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR, DMA_CCR_TCIE );

    if( ( 0u != ( DMA_FLAG_TC & flagStatus ) ) &&
        ( 0u != tcIrqEnabled                 )    )
    {
        Dma_Clear_Flags( dmaBus, dmaChannel, DMA_FLAG_TC );

        if( DMA_NULL_PTR != dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferCompleteCallback )
        {
            dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferCompleteCallback();
        }
        else
        {
            /* Interrupt callback is not configured */
        }
    }
    else
    {
        /* Interrupt is not enabled or the flag is not active */
    }

    const uint32_t teIrqEnabled = READ_BIT( DMA_CHANNEL_REG( dmaBus, dmaChannel )->CCR, DMA_CCR_TEIE );

    if( ( 0u != ( DMA_FLAG_TE & flagStatus ) ) &&
        ( 0u != teIrqEnabled                 )    )
    {
        Dma_Clear_Flags( dmaBus, dmaChannel, DMA_FLAG_TE );

        if( DMA_NULL_PTR != dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferErrorCallback )
        {
            dma_PeriphConf[ dmaBus ].IsrCallbacks[ dmaChannel ].TransferErrorCallback();
        }
        else
        {
            /* Interrupt callback is not configured */
        }
    }
    else
    {
        /* Interrupt is not enabled or the flag is not active */
    }
}


/**
 * \brief Interrupt handler of DMA1 channel 1 (vector DMA1_CHANNEL1).
 */
static void Dma_Dma1Channel1_IsrHandler( void )
{
    Dma_GlobalIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1 );
}


/**
 * \brief Interrupt handler of DMA1 channels 2 and 3 (vector DMA1_CHANNEL2_3).
 */
static void Dma_Dma1Channel2_3_IsrHandler( void )
{
    for( uint32_t channelId = DMA_CHANNEL_2; DMA_CHANNEL_3 >= channelId; channelId++ )
    {
        Dma_GlobalIsrHandler( DMA_PERIPH_1, (dma_ChannelId_t)channelId );
    }
}


#if defined(DMA1_Channel6)
/**
 * \brief Interrupt handler of DMA1 channels 4 to 7 (vector DMAMUX1_DMA1_CH4_5_6_7).
 */
static void Dma_Dma1Channel4_7_IsrHandler( void )
{
    for( uint32_t channelId = DMA_CHANNEL_4; DMA_CHANNEL_7 >= channelId; channelId++ )
    {
        Dma_GlobalIsrHandler( DMA_PERIPH_1, (dma_ChannelId_t)channelId );
    }
}
#elif defined(DMA1_Channel4)
/**
 * \brief Interrupt handler of DMA1 channels 4 and 5 (vector DMAMUX1_DMA1_CH4_5).
 */
static void Dma_Dma1Channel4_5_IsrHandler( void )
{
    for( uint32_t channelId = DMA_CHANNEL_4; DMA_CHANNEL_5 >= channelId; channelId++ )
    {
        Dma_GlobalIsrHandler( DMA_PERIPH_1, (dma_ChannelId_t)channelId );
    }
}
#endif
