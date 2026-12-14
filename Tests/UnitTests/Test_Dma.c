/**
 * \author Mr.Nobody
 * \file Test_Dma.c
 * \ingroup Dma
 * \brief Unit tests of Direct Memory Access (DMA) module.
 *
 * Dma.c is compiled unchanged with real LL drivers. DMA and DMAMUX1 registers
 * are emulated by RegMem (host memory at MCU addresses), RCC and NVIC modules
 * are mocked by CMock.
 *
 * \note Emulated registers are plain memory. Writes to the flag clear register
 *       (IFCR) do not clear flags in ISR, tests check the value written to the
 *       clear register (last write). Channel enable bit (EN) is not cleared by
 *       hardware at the end of transfer.
 * \note STM32C0 has one DMA peripheral (DMA1) with 3 channels (STM32C011, C031),
 *       5 channels (STM32C051, C071) or 7 channels (STM32C091, C092). DMAMUX1
 *       channel n - 1 serves DMA1 channel n, expected registers are calculated
 *       independently of the module. Vectors are shared: channel 1, channels
 *       2 - 3 and channels 4 - 5 (4 - 7) with DMAMUX1. Tests of channels 4 and
 *       above are ignored on devices with 3 channels.
 */

/* ============================= INCLUDES =================================== */
#include <string.h>                         /* memset                         */
#include "unity.h"                          /* Unity testing framework        */
#include "RegMem.h"                         /* Register memory emulation      */
#include "Dma_Port.h"                       /* Module under test              */
#include "MockRcc_Port.h"                   /* RCC module mock                */
#include "MockNvic_Port.h"                  /* NVIC module mock               */
#include "Stm32_dma.h"                      /* DMA registers definition       */
#include "Stm32_dmamux.h"                   /* DMAMUX registers definition    */
/* ============================= TYPEDEFS =================================== */

/** Configuration parameter made invalid by the tests */
typedef enum
{
    UTDMA_PARAM_REQUEST = 0, /**< Peripheral request             */
    UTDMA_PARAM_MODE,        /**< Transfer mode                  */
    UTDMA_PARAM_DIRECTION,   /**< Transfer direction             */
    UTDMA_PARAM_PRIORITY,    /**< Channel priority               */
    UTDMA_PARAM_PERIPH_INC,  /**< Peripheral address increment   */
    UTDMA_PARAM_MEMORY_INC,  /**< Memory address increment       */
    UTDMA_PARAM_PERIPH_SIZE, /**< Peripheral transfer size       */
    UTDMA_PARAM_MEMORY_SIZE, /**< Memory transfer size           */
    UTDMA_PARAM_CNT          /**< Count of parameters            */
}   utDma_Param_t;

/* ======================= FORWARD DECLARATIONS ============================= */

static DMA_Channel_TypeDef *     UtDma_Get_ChannelReg           ( dma_ChannelId_t dmaChannel );
static DMAMUX_Channel_TypeDef *  UtDma_Get_MuxReg               ( dma_ChannelId_t dmaChannel );
static void                      UtDma_Expect_ClockState        ( rcc_PeriphId_t periphId,
                                                                  rcc_FunctionState_t clockState );
static void                      UtDma_Expect_ClockActivation   ( rcc_PeriphId_t periphId );
static void                      UtDma_Set_InvalidParameter     ( dma_ConfigStruct_t * const dmaConfig,
                                                                  utDma_Param_t paramIdx );
static nvic_IsrCallback_t        UtDma_Capture_IsrHandler       ( dma_ChannelId_t dmaChannel );
static nvic_RequestState_t       UtDma_Nvic_HandlerCallback     ( nvic_PeriphIrqList_t irqId,
                                                                  const nvic_IsrCallback_t irqHandler,
                                                                  int cmockNumCalls );
static void                      UtDma_TransferCompleteCallback ( void );
static void                      UtDma_HalfTransferCallback     ( void );
static void                      UtDma_TransferErrorCallback    ( void );

/* ========================= SYMBOLIC CONSTANTS ============================= */

/** All flags of channel 1 (GIF, TCIF, HTIF, TEIF), other channels are shifted by 4 bits */
#define TEST_DMA_CHANNEL1_FLAGS             ( DMA_IFCR_CGIF1 | DMA_IFCR_CTCIF1 | DMA_IFCR_CHTIF1 | DMA_IFCR_CTEIF1 )

/** Distance of flags of consecutive channels in ISR / IFCR */
#define TEST_DMA_FLAG_SHIFT                 ( 4u )

/** Distance of registers of consecutive DMA channels */
#define TEST_DMA_CHANNEL_REG_SIZE           ( DMA1_Channel2_BASE - DMA1_Channel1_BASE )

/** Distance of registers of consecutive DMAMUX1 channels */
#define TEST_DMA_MUX_REG_SIZE               ( DMAMUX1_Channel1_BASE - DMAMUX1_Channel0_BASE )

/** Value used to pre-fill structures with non default data */
#define TEST_DMA_FILL_VALUE                 ( 0xA5 )

/** Data count of the configuration tests */
#define TEST_DMA_DATA_COUNT                 ( 16u )

/** Data count written to a write protected channel */
#define TEST_DMA_DATA_COUNT_OTHER           ( 10u )

/** Sequence number of the second executed callback */
#define TEST_DMA_SEQ_SECOND                 ( 2u )

/** DMAMUX1 request identifications of RM0490 Table 49 */
#define TEST_DMA_REQ_ID_ADC1                ( 5u )
#define TEST_DMA_REQ_ID_I2C1_RX             ( 10u )
#define TEST_DMA_REQ_ID_I2C1_TX             ( 11u )
#define TEST_DMA_REQ_ID_SPI1_RX             ( 16u )
#define TEST_DMA_REQ_ID_SPI1_TX             ( 17u )
#define TEST_DMA_REQ_ID_TIM1_CH1            ( 20u )
#define TEST_DMA_REQ_ID_TIM1_UP             ( 25u )
#define TEST_DMA_REQ_ID_TIM3_CH1            ( 32u )
#define TEST_DMA_REQ_ID_TIM16_CH1           ( 44u )
#define TEST_DMA_REQ_ID_TIM17_UP            ( 49u )
#define TEST_DMA_REQ_ID_USART1_RX           ( 50u )
#define TEST_DMA_REQ_ID_USART1_TX           ( 51u )
#define TEST_DMA_REQ_ID_USART2_RX           ( 52u )
#define TEST_DMA_REQ_ID_USART2_TX           ( 53u )
#define TEST_DMA_REQ_ID_GENERATOR0          ( 1u )
#define TEST_DMA_REQ_ID_GENERATOR3          ( 4u )

/** Peripheral (source) address used by tests */
#define TEST_DMA_PERIPH_ADDR                ( 0x20000100u )

/** Memory (destination) address used by tests */
#define TEST_DMA_MEMORY_ADDR                ( 0x20000200u )

/** Index of the last channel of DMA peripheral */
#define TEST_DMA_LAST_CHANNEL               ( (dma_ChannelId_t)( DMA_CHANNEL_CNT - 1u ) )

/** Vector of DMA1 channels 4 and above (shared with DMAMUX1) from the device definition */
#if defined(DMA1_Channel6)
#define TEST_DMA_IRQ_CH4_UP                 ( NVIC_PERIPH_IRQ_DMAMUX1_DMA1_CH4_5_6_7 )
#elif defined(DMA1_Channel4)
#define TEST_DMA_IRQ_CH4_UP                 ( NVIC_PERIPH_IRQ_DMAMUX1_DMA1_CH4_5 )
#else
/* Devices with 3 channels: no DMA1 channel on the DMAMUX1 vector */
#endif /* DMA1_Channel6 */

/* ============================== MACROS ==================================== */

/** Count of items of an array */
#define TEST_DMA_ARRAY_CNT( array )         ( sizeof( array ) / sizeof( ( array )[ 0u ] ) )

/* ========================== LOCAL VARIABLES =============================== */

/** NVIC vector of every DMA channel */
static const nvic_PeriphIrqList_t utDma_IrqLut[ DMA_CHANNEL_CNT ] =
{
    NVIC_PERIPH_IRQ_DMA1_CHANNEL1,
    NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3,
    NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3,
#if defined(DMA1_Channel4)
    TEST_DMA_IRQ_CH4_UP,
#endif
#if defined(DMA1_Channel5)
    TEST_DMA_IRQ_CH4_UP,
#endif
#if defined(DMA1_Channel6)
    TEST_DMA_IRQ_CH4_UP,
#endif
#if defined(DMA1_Channel7)
    TEST_DMA_IRQ_CH4_UP,
#endif
};

/** Interrupt handler registered to the NVIC mock */
static nvic_IsrCallback_t utDma_CapturedIsr = DMA_NULL_PTR;

/** Count of executed callbacks (sequence counter) */
static uint32_t utDma_CallbackCnt = 0u;

/** Sequence number of last transfer complete callback execution (0 - not executed) */
static uint32_t utDma_TransferCompleteSeq = 0u;

/** Sequence number of last half transfer callback execution (0 - not executed) */
static uint32_t utDma_HalfTransferSeq = 0u;

/** Sequence number of last transfer error callback execution (0 - not executed) */
static uint32_t utDma_TransferErrorSeq = 0u;

/* ============================ TEST FIXTURE ================================ */

void setUp( void )
{
    TEST_ASSERT_EQUAL( REGMEM_REQUEST_OK, RegMem_Reset() );

    utDma_CapturedIsr         = DMA_NULL_PTR;
    utDma_CallbackCnt         = 0u;
    utDma_TransferCompleteSeq = 0u;
    utDma_HalfTransferSeq     = 0u;
    utDma_TransferErrorSeq    = 0u;
}


void tearDown( void )
{
    /* Mocks are verified by generated runner */
}

/* ========================== MODULE VERSION ================================ */

/**
 * \brief   Dma_Get_ModuleVersion() returns version of the module.
 *
 * \details Reads the module version structure.
 *
 * \par Expected results
 * - Version is 1.0.0 (Major 1, Minor 0, Patch 0).
 */
void Ut_Dma_Get_ModuleVersion_ReturnsVersion( void )
{
    dma_ModuleVersion_t version = Dma_Get_ModuleVersion();

    TEST_ASSERT_EQUAL_UINT8( 1u, version.Major );
    TEST_ASSERT_EQUAL_UINT8( 0u, version.Minor );
    TEST_ASSERT_EQUAL_UINT8( 0u, version.Patch );
}

/* ========================= DEFAULT CONFIGURATION ========================== */

/**
 * \brief   Dma_Get_DefaultConfig() fills default configuration.
 *
 * \details Configuration structure is pre-filled with non default values.
 *
 * \par Expected results
 * - DMA1 channel 1, peripheral to memory, normal mode, static addresses 0,
 *   8 bit transfers, 0 data, no peripheral request (MEM2MEM), low priority,
 *   no callbacks.
 */
void Ut_Dma_Get_DefaultConfig_FillsDefaults( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)memset( &dmaConfig, TEST_DMA_FILL_VALUE, sizeof( dmaConfig ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DefaultConfig( &dmaConfig ) );

    TEST_ASSERT_EQUAL( DMA_PERIPH_1,               dmaConfig.DmaPeriphId );
    TEST_ASSERT_EQUAL( DMA_CHANNEL_1,              dmaConfig.DmaChannel );
    TEST_ASSERT_EQUAL( DMA_DIR_PERIPH_TO_MEMORY,   dmaConfig.Direction );
    TEST_ASSERT_EQUAL( DMA_TRANSFER_MODE_NORMAL,   dmaConfig.TransferMode );
    TEST_ASSERT_EQUAL_HEX32( 0u,                   dmaConfig.PeriphAddress );
    TEST_ASSERT_EQUAL_HEX32( 0u,                   dmaConfig.MemoryAddress );
    TEST_ASSERT_EQUAL( DMA_PERIPH_ADDR_STATIC,     dmaConfig.PeriphAddrIncrement );
    TEST_ASSERT_EQUAL( DMA_MEMORY_ADDR_STATIC,     dmaConfig.MemoryAddrIncrement );
    TEST_ASSERT_EQUAL( DMA_TRANSFER_SIZE_8BIT,     dmaConfig.PeriphTransferSize );
    TEST_ASSERT_EQUAL( DMA_TRANSFER_SIZE_8BIT,     dmaConfig.MemoryTransferSize );
    TEST_ASSERT_EQUAL_UINT32( 0u,                  dmaConfig.DataCount );
    TEST_ASSERT_EQUAL( DMA_REQ_MEM2MEM,            dmaConfig.PeripheralReqId );
    TEST_ASSERT_EQUAL( DMA_PRIORITY_LOW,           dmaConfig.Priority );
    TEST_ASSERT_NULL( dmaConfig.TransferCompleteCallback );
    TEST_ASSERT_NULL( dmaConfig.HalfTransferCallback );
    TEST_ASSERT_NULL( dmaConfig.TransferErrorCallback );
}


/**
 * \brief   Dma_Get_DefaultConfig() rejects null pointer.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned.
 */
void Ut_Dma_Get_DefaultConfig_NullPointer_ReturnsError( void )
{
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_DefaultConfig( DMA_NULL_PTR ) );
}

/* ============================ INITIALIZATION ============================== */

/**
 * \brief   Dma_Init() activates inactive clock and configures the channel.
 *
 * \details Last channel of DMA1, memory to memory, both addresses incremented,
 *          32 bit transfers, 16 data, very high priority, all callbacks configured.
 *
 * \par Expected results
 * - RCC clock of DMA1 is read and activated, DMAMUX1 clock is not handled
 *   separately (strict mock).
 * - CCR contains MEM2MEM, increments, sizes and priority, channel disabled.
 * - CPAR, CMAR, CNDTR hold source, destination and data count.
 * - DMAMUX1 channel of the DMA channel selects no request (MEM2MEM = 0).
 * - Callbacks are stored.
 */
void Ut_Dma_Init_ClockInactive_ActivatesClockAndConfiguresChannel( void )
{
    dma_ConfigStruct_t          dmaConfig;
    dma_IsrCallback_t           callback   = DMA_NULL_PTR;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL );

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.DmaPeriphId              = DMA_PERIPH_1;
    dmaConfig.DmaChannel               = TEST_DMA_LAST_CHANNEL;
    dmaConfig.Direction                = DMA_DIR_MEMORY_TO_MEMORY;
    dmaConfig.PeriphAddress            = TEST_DMA_PERIPH_ADDR;
    dmaConfig.MemoryAddress            = TEST_DMA_MEMORY_ADDR;
    dmaConfig.PeriphAddrIncrement      = DMA_PERIPH_ADDR_INCREMENT;
    dmaConfig.MemoryAddrIncrement      = DMA_MEMORY_ADDR_INCREMENT;
    dmaConfig.PeriphTransferSize       = DMA_TRANSFER_SIZE_32BIT;
    dmaConfig.MemoryTransferSize       = DMA_TRANSFER_SIZE_32BIT;
    dmaConfig.DataCount                = TEST_DMA_DATA_COUNT;
    dmaConfig.PeripheralReqId          = DMA_REQ_MEM2MEM;
    dmaConfig.Priority                 = DMA_PRIORITY_VERYHIGH;
    dmaConfig.TransferCompleteCallback = UtDma_TransferCompleteCallback;
    dmaConfig.HalfTransferCallback     = UtDma_HalfTransferCallback;
    dmaConfig.TransferErrorCallback    = UtDma_TransferErrorCallback;

    UtDma_Get_MuxReg( TEST_DMA_LAST_CHANNEL )->CCR = LL_DMAMUX_REQ_USART1_RX;  /* Previous request */

    UtDma_Expect_ClockActivation( RCC_PERIPH_DMA1 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_MEM2MEM | DMA_CCR_PINC | DMA_CCR_MINC | DMA_CCR_PSIZE_1 |
                             DMA_CCR_MSIZE_1 | DMA_CCR_PL, channelReg->CCR );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_PERIPH_ADDR, channelReg->CPAR );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_MEMORY_ADDR, channelReg->CMAR );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_DATA_COUNT, channelReg->CNDTR );
    TEST_ASSERT_EQUAL_HEX32( LL_DMAMUX_REQ_MEM2MEM, UtDma_Get_MuxReg( TEST_DMA_LAST_CHANNEL )->CCR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Get_TransferCompleteIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_TransferCompleteCallback, callback );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Get_HalfTransferIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_HalfTransferCallback, callback );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Get_TransferErrorIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_TransferErrorCallback, callback );
}


/**
 * \brief   Dma_Init() does not activate already active clock.
 *
 * \details RCC mock reports active DMA1 clock, default configuration of DMA1
 *          channel 1 is initialized.
 *
 * \par Expected results
 * - Only clock state is read, Rcc_Set_PeriphActive() is not called.
 * - DMA_REQUEST_OK is returned.
 */
void Ut_Dma_Init_ClockActive_DoesNotReactivate( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
}


/**
 * \brief   Dma_Init() routes peripheral request and configures different transfer sizes.
 *
 * \details DMA1 channel 3, USART2 RX request, 8 bit peripheral, 32 bit memory.
 *
 * \par Expected results
 * - DMAMUX1 channel 2 (DMA1 channel 3) selects USART2 RX request.
 * - CCR contains PSIZE byte and MSIZE word (packing done by the channel).
 */
void Ut_Dma_Init_PeripheralRequest_RoutedByDmamux( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.DmaChannel         = DMA_CHANNEL_3;
    dmaConfig.PeripheralReqId    = DMA_REQ_USART2_RX;
    dmaConfig.PeriphTransferSize = DMA_TRANSFER_SIZE_8BIT;
    dmaConfig.MemoryTransferSize = DMA_TRANSFER_SIZE_32BIT;

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL_HEX32( LL_DMAMUX_REQ_USART2_RX, DMAMUX1_Channel2->CCR );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_MSIZE_1,
                             UtDma_Get_ChannelReg( DMA_CHANNEL_3 )->CCR & ( DMA_CCR_PSIZE | DMA_CCR_MSIZE ) );
}


/**
 * \brief   Dma_Init() disables enabled channel before configuration.
 *
 * \details Channel is enabled with transfer complete interrupt.
 *
 * \par Expected results
 * - DMA_REQUEST_OK, channel is disabled (EN cleared), interrupt enable kept.
 * - Channel configuration is written (CPAR).
 */
void Ut_Dma_Init_ChannelEnabled_DisablesChannelFirst( void )
{
    dma_ConfigStruct_t          dmaConfig;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_1 );

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.PeriphAddress = TEST_DMA_PERIPH_ADDR;
    channelReg->CCR         = DMA_CCR_EN | DMA_CCR_TCIE;

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CCR & DMA_CCR_EN );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TCIE, channelReg->CCR & DMA_CCR_TCIE );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_PERIPH_ADDR, channelReg->CPAR );
}


/**
 * \brief   Dma_Init() accepts memory to memory direction on DMA1.
 *
 * \details STM32C0 DMA1 supports memory to memory transfer (MEM2MEM).
 *
 * \par Expected results
 * - DMA_REQUEST_OK, MEM2MEM set in CCR of DMA1 channel 1.
 */
void Ut_Dma_Init_MemToMem_Accepted( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.Direction = DMA_DIR_MEMORY_TO_MEMORY;

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_MEM2MEM,
                             UtDma_Get_ChannelReg( DMA_CHANNEL_1 )->CCR & ( DMA_CCR_MEM2MEM | DMA_CCR_DIR ) );
}


/**
 * \brief   Dma_Init() rejects data count above 16 bit CNDTR range.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned.
 */
void Ut_Dma_Init_DataCountOutOfRange_ReturnsError( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.DataCount = DMA_DATA_COUNT_MAX + 1u;

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ) );
}


/**
 * \brief   Dma_Init() rejects invalid value of every configuration parameter.
 *
 * \details Default configuration with one invalid parameter: peripheral request
 *          above DMAREQ_ID, transfer mode, direction, priority, peripheral and
 *          memory increment, peripheral and memory transfer size.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR for every invalid parameter (clock is read every time).
 */
void Ut_Dma_Init_InvalidParameter_ReturnsError( void )
{
    dma_ConfigStruct_t dmaConfig;

    for( uint32_t paramIdx = 0u; UTDMA_PARAM_CNT > paramIdx; paramIdx++ )
    {
        (void)Dma_Get_DefaultConfig( &dmaConfig );
        UtDma_Set_InvalidParameter( &dmaConfig, (utDma_Param_t)paramIdx );

        UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_ACTIVE );

        TEST_ASSERT_EQUAL_MESSAGE( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ), "Invalid parameter accepted" );
    }
}


/**
 * \brief   Dma_Init() reports error of clock state read.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned, clock is not activated (strict mock).
 */
void Ut_Dma_Init_RccStateError_ReturnsError( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );

    Rcc_Get_PeriphState_ExpectAndReturn( RCC_PERIPH_DMA1, DMA_NULL_PTR, RCC_REQUEST_ERROR );
    Rcc_Get_PeriphState_IgnoreArg_funcState();

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ) );
}


/**
 * \brief   Dma_Init() reports error of DMA clock activation.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned, channel is not configured.
 */
void Ut_Dma_Init_RccActivationError_ReturnsError( void )
{
    dma_ConfigStruct_t dmaConfig;

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.PeriphAddress = TEST_DMA_PERIPH_ADDR;

    UtDma_Expect_ClockState( RCC_PERIPH_DMA1, RCC_FUNCTION_INACTIVE );
    Rcc_Set_PeriphActive_ExpectAndReturn( RCC_PERIPH_DMA1, RCC_REQUEST_ERROR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_ChannelReg( DMA_CHANNEL_1 )->CPAR );
}


/**
 * \brief   Dma_Init() rejects null pointer and invalid identifiers.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned, RCC is not called (strict mock).
 */
void Ut_Dma_Init_InvalidConfig_ReturnsErrorWithoutRccAccess( void )
{
    dma_ConfigStruct_t dmaConfig;

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( DMA_NULL_PTR ) );

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.DmaPeriphId = DMA_PERIPH_CNT;
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ) );

    (void)Dma_Get_DefaultConfig( &dmaConfig );
    dmaConfig.DmaChannel = DMA_CHANNEL_CNT;
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Init( &dmaConfig ) );
}

/* ========================= TRANSFER ACTIVATION ============================ */

/**
 * \brief   Dma_Set_TransferActive() clears channel flags and enables channel.
 *
 * \details Every channel of DMA1.
 *
 * \par Expected results
 * - DMA_REQUEST_OK, EN set.
 * - All four flags of the channel (incl. GIF - channel disabled) written to IFCR
 *   at channel offset ( 4 x channel index ).
 */
void Ut_Dma_Set_TransferActive_AllChannels_ClearsFlagsAndEnables( void )
{
    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        TEST_ASSERT_EQUAL( REGMEM_REQUEST_OK, RegMem_Reset() );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( DMA_PERIPH_1, (dma_ChannelId_t)channelIdx ) );
        TEST_ASSERT_EQUAL_HEX32( DMA_CCR_EN, UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CCR & DMA_CCR_EN );
        TEST_ASSERT_EQUAL_HEX32( TEST_DMA_CHANNEL1_FLAGS << ( channelIdx * TEST_DMA_FLAG_SHIFT ), DMA1->IFCR );
    }
}


/**
 * \brief   Dma_Set_TransferActive() reports transfer error.
 *
 * \details Transfer error flag of DMA1 channel 3 stays active after enable
 *          (emulated register is not cleared by IFCR write).
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned.
 */
void Ut_Dma_Set_TransferActive_TransferError_ReturnsError( void )
{
    DMA1->ISR = DMA_ISR_TEIF3;

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferActive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
}


/**
 * \brief   Dma_Set_TransferActive() refuses circular mode in memory to memory direction.
 *
 * \details DMA1 channel 2: MEM2MEM and CIRC, then MEM2MEM only, then CIRC only.
 *
 * \par Expected results
 * - MEM2MEM + CIRC: DMA_REQUEST_ERROR, channel not enabled, flags not cleared.
 * - MEM2MEM only and CIRC only: DMA_REQUEST_OK, channel enabled.
 */
void Ut_Dma_Set_TransferActive_MemToMemCircular_Refused( void )
{
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_2 );

    channelReg->CCR = DMA_CCR_MEM2MEM | DMA_CCR_CIRC;
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferActive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CCR & DMA_CCR_EN );
    TEST_ASSERT_EQUAL_HEX32( 0u, DMA1->IFCR );

    channelReg->CCR = DMA_CCR_MEM2MEM;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_EN, channelReg->CCR & DMA_CCR_EN );

    channelReg->CCR = DMA_CCR_CIRC;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_EN, channelReg->CCR & DMA_CCR_EN );
}


/**
 * \brief   Dma_Set_TransferInactive() disables channel and clears its flags.
 *
 * \details DMA1 channel 1 is enabled with transfer complete and half transfer
 *          interrupts.
 *
 * \par Expected results
 * - DMA_REQUEST_OK, EN cleared, interrupt enables restored.
 * - All flags of channel 1 (incl. GIF - channel already disabled) written to IFCR.
 */
void Ut_Dma_Set_TransferInactive_EnabledChannel_DisablesAndClearsFlags( void )
{
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_1 );

    channelReg->CCR = DMA_CCR_EN | DMA_CCR_TCIE | DMA_CCR_HTIE;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferInactive( DMA_PERIPH_1, DMA_CHANNEL_1 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TCIE | DMA_CCR_HTIE, channelReg->CCR );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_CHANNEL1_FLAGS, DMA1->IFCR );
}


/**
 * \brief   Dma_Get_TransferState() reports channel enable state.
 *
 * \details Last channel of DMA1.
 *
 * \par Expected results
 * - EN set: DMA_FUNCTION_ACTIVE, EN cleared: DMA_FUNCTION_INACTIVE.
 */
void Ut_Dma_Get_TransferState_ReportsEnableBit( void )
{
    dma_FunctionState_t         state      = DMA_FUNCTION_INACTIVE;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL );

    channelReg->CCR = DMA_CCR_EN;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferState( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_ACTIVE, state );

    channelReg->CCR = 0u;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferState( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_INACTIVE, state );
}


/**
 * \brief   Channel activation functions control the channel like transfer
 *          activation functions.
 *
 * \par Expected results
 * - Dma_Set_ChannelActive() sets EN, Dma_Get_ChannelState() reports active.
 * - Dma_Set_ChannelInactive() clears EN, Dma_Get_ChannelState() reports inactive.
 */
void Ut_Dma_Set_ChannelActive_ControlsChannelEnable( void )
{
    dma_FunctionState_t state = DMA_FUNCTION_INACTIVE;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_ChannelActive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_ChannelState( DMA_PERIPH_1, DMA_CHANNEL_3, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_ACTIVE, state );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_ChannelInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_ChannelState( DMA_PERIPH_1, DMA_CHANNEL_3, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_INACTIVE, state );
}

/* ======================= CHANNEL CONFIGURATION ============================ */

/**
 * \brief   Transfer direction is written to CCR and read back.
 *
 * \details All directions on DMA1 channel 2.
 *
 * \par Expected results
 * - DIR / MEM2MEM hold requested direction, getter returns it.
 */
void Ut_Dma_Set_Direction_AllDirections_RoundTrip( void )
{
    static const dma_Direction_t directionLut[] =
    {
        DMA_DIR_MEMORY_TO_PERIPH,
        DMA_DIR_MEMORY_TO_MEMORY,
        DMA_DIR_PERIPH_TO_MEMORY
    };
    dma_Direction_t direction = DMA_DIR_PERIPH_TO_MEMORY;

    for( uint32_t idx = 0u; TEST_DMA_ARRAY_CNT( directionLut ) > idx; idx++ )
    {
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_Direction( DMA_PERIPH_1, DMA_CHANNEL_2, directionLut[ idx ] ) );
        TEST_ASSERT_EQUAL_HEX32( directionLut[ idx ],
                                 UtDma_Get_ChannelReg( DMA_CHANNEL_2 )->CCR & ( DMA_CCR_DIR | DMA_CCR_MEM2MEM ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_Direction( DMA_PERIPH_1, DMA_CHANNEL_2, &direction ) );
        TEST_ASSERT_EQUAL( directionLut[ idx ], direction );
    }

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_Direction( DMA_PERIPH_1, DMA_CHANNEL_2, (dma_Direction_t)DMA_CCR_EN ) );
}


/**
 * \brief   Transfer mode is written to CCR and read back.
 *
 * \par Expected results
 * - CIRC set for circular mode and cleared for normal mode.
 */
void Ut_Dma_Set_TransferMode_RoundTrip( void )
{
    dma_TransferMode_t          mode       = DMA_TRANSFER_MODE_NORMAL;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_3 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_TRANSFER_MODE_CIRCULAR ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_CIRC, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_3, &mode ) );
    TEST_ASSERT_EQUAL( DMA_TRANSFER_MODE_CIRCULAR, mode );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_TRANSFER_MODE_NORMAL ) );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_3, &mode ) );
    TEST_ASSERT_EQUAL( DMA_TRANSFER_MODE_NORMAL, mode );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_3, (dma_TransferMode_t)DMA_CCR_EN ) );
}


/**
 * \brief   Peripheral and memory addresses are written to CPAR / CMAR.
 *
 * \par Expected results
 * - CPAR holds peripheral address, CMAR memory address, getters return them
 *   (memory address getter reads CMAR, not CPAR).
 */
void Ut_Dma_Set_Addresses_RoundTrip( void )
{
    dma_PeriphAddr_t            periphAddr = 0u;
    dma_MemoryAddr_t            memoryAddr = 0u;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_PeriphAddr( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, TEST_DMA_PERIPH_ADDR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_MemoryAddr( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, TEST_DMA_MEMORY_ADDR ) );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_PERIPH_ADDR, channelReg->CPAR );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_MEMORY_ADDR, channelReg->CMAR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeriphAddr( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &periphAddr ) );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_PERIPH_ADDR, periphAddr );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_MemoryAddr( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &memoryAddr ) );
    TEST_ASSERT_EQUAL_HEX32( TEST_DMA_MEMORY_ADDR, memoryAddr );
}


/**
 * \brief   Address increments are written to CCR and read back.
 *
 * \par Expected results
 * - PINC / MINC follow requested increment, getters return it.
 * - Invalid increment values are rejected.
 */
void Ut_Dma_Set_AddrIncrement_RoundTrip( void )
{
    dma_PeriphAddrInc_t         periphInc  = DMA_PERIPH_ADDR_STATIC;
    dma_MemoryAddrInc_t         memoryInc  = DMA_MEMORY_ADDR_STATIC;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_PeriphAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, DMA_PERIPH_ADDR_INCREMENT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_MemoryAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, DMA_MEMORY_ADDR_INCREMENT ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_PINC | DMA_CCR_MINC, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeriphAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &periphInc ) );
    TEST_ASSERT_EQUAL( DMA_PERIPH_ADDR_INCREMENT, periphInc );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_MemoryAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, &memoryInc ) );
    TEST_ASSERT_EQUAL( DMA_MEMORY_ADDR_INCREMENT, memoryInc );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_PeriphAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, DMA_PERIPH_ADDR_STATIC ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_MemoryAddrIncrement( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, DMA_MEMORY_ADDR_STATIC ) );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CCR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeriphAddrIncrement( DMA_PERIPH_1,
                                                    TEST_DMA_LAST_CHANNEL,
                                                    (dma_PeriphAddrInc_t)DMA_CCR_EN ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_MemoryAddrIncrement( DMA_PERIPH_1,
                                                    TEST_DMA_LAST_CHANNEL,
                                                    (dma_MemoryAddrInc_t)DMA_CCR_EN ) );
}


/**
 * \brief   Transfer sizes are written to CCR and read back.
 *
 * \details All sizes on peripheral and memory side.
 *
 * \par Expected results
 * - PSIZE / MSIZE hold byte (0), half word (1), word (2), getters return sizes.
 */
void Ut_Dma_Set_TransferSize_AllSizes_RoundTrip( void )
{
    static const uint32_t       psizeLut[ DMA_TRANSFER_SIZE_CNT ] = { 0u, DMA_CCR_PSIZE_0, DMA_CCR_PSIZE_1 };
    static const uint32_t       msizeLut[ DMA_TRANSFER_SIZE_CNT ] = { 0u, DMA_CCR_MSIZE_0, DMA_CCR_MSIZE_1 };
    dma_TransferSize_t          readSize   = DMA_TRANSFER_SIZE_8BIT;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_3 );

    for( uint32_t size = 0u; DMA_TRANSFER_SIZE_CNT > size; size++ )
    {
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                           Dma_Set_PeriphTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, (dma_TransferSize_t)size ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                           Dma_Set_MemoryTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, (dma_TransferSize_t)size ) );
        TEST_ASSERT_EQUAL_HEX32( psizeLut[ size ] | msizeLut[ size ], channelReg->CCR );

        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeriphTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, &readSize ) );
        TEST_ASSERT_EQUAL( size, readSize );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_MemoryTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, &readSize ) );
        TEST_ASSERT_EQUAL( size, readSize );
    }

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeriphTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_TRANSFER_SIZE_CNT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_MemoryTransferSize( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_TRANSFER_SIZE_CNT ) );
}


/**
 * \brief   Data count is written to CNDTR and read back, range is checked.
 *
 * \par Expected results
 * - 0xFFFF accepted, 0x10000 rejected (CNDTR unchanged).
 */
void Ut_Dma_Set_DataCount_RangeChecked( void )
{
    dma_DataCount_t             dataCount  = 0u;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_2 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_DataCount( DMA_PERIPH_1, DMA_CHANNEL_2, DMA_DATA_COUNT_MAX ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_DATA_COUNT_MAX, channelReg->CNDTR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DataCount( DMA_PERIPH_1, DMA_CHANNEL_2, &dataCount ) );
    TEST_ASSERT_EQUAL_UINT32( DMA_DATA_COUNT_MAX, dataCount );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_DataCount( DMA_PERIPH_1, DMA_CHANNEL_2, DMA_DATA_COUNT_MAX + 1u ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_DATA_COUNT_MAX, channelReg->CNDTR );
}


/**
 * \brief   Peripheral request is written to DMAMUX1 channel of the DMA channel and read back.
 *
 * \details DMA1 channel 3 (DMAMUX1 channel 2), SPI1 TX request. Request
 *          identifier above DMAREQ_ID field.
 *
 * \par Expected results
 * - DMAREQ_ID of DMAMUX1 channel 2 holds SPI1 TX request, other bits of the
 *   register (synchronization) kept, getter returns DMA_REQ_SPI1_TX.
 * - Identifier above DMAREQ_ID field rejected, register unchanged.
 */
void Ut_Dma_Set_PeripheralRequest_RoundTrip( void )
{
    dma_PeriphReqId_t requestId = DMA_REQ_MEM2MEM;

    DMAMUX1_Channel2->CCR = DMAMUX_CxCR_SOIE;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_PeripheralRequest( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_REQ_SPI1_TX ) );
    TEST_ASSERT_EQUAL_HEX32( DMAMUX_CxCR_SOIE | LL_DMAMUX_REQ_SPI1_TX, DMAMUX1_Channel2->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeripheralRequest( DMA_PERIPH_1, DMA_CHANNEL_3, &requestId ) );
    TEST_ASSERT_EQUAL( DMA_REQ_SPI1_TX, requestId );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeripheralRequest( DMA_PERIPH_1,
                                                  DMA_CHANNEL_3,
                                                  (dma_PeriphReqId_t)( DMAMUX_CxCR_DMAREQ_ID + 1u ) ) );
    TEST_ASSERT_EQUAL_HEX32( DMAMUX_CxCR_SOIE | LL_DMAMUX_REQ_SPI1_TX, DMAMUX1_Channel2->CCR );
}


/**
 * \brief   Every DMA channel has its own DMAMUX1 channel.
 *
 * \details Request ( channel number + 1 ) is set for every channel of DMA1.
 *
 * \par Expected results
 * - DMAMUX1 channel ( channel index ) holds the request of the channel, no
 *   other DMAMUX1 channel is changed, getter returns it.
 */
void Ut_Dma_Set_PeripheralRequest_EveryChannel_OwnDmamuxChannel( void )
{
    dma_PeriphReqId_t requestId = DMA_REQ_MEM2MEM;

    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        const uint32_t reqValue = channelIdx + 1u;

        TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                           Dma_Set_PeripheralRequest( DMA_PERIPH_1,
                                                      (dma_ChannelId_t)channelIdx,
                                                      (dma_PeriphReqId_t)reqValue ) );
    }

    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        const uint32_t reqValue = channelIdx + 1u;

        TEST_ASSERT_EQUAL_HEX32( reqValue, UtDma_Get_MuxReg( (dma_ChannelId_t)channelIdx )->CCR );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                           Dma_Get_PeripheralRequest( DMA_PERIPH_1, (dma_ChannelId_t)channelIdx, &requestId ) );
        TEST_ASSERT_EQUAL( reqValue, requestId );
    }
}


/**
 * \brief   DMAMUX1 request identifications of the STM32C0 request table.
 *
 * \details Identifications of the module enum are compared with the request
 *          numbers of RM0490 Table 49 for peripherals present on every device.
 *
 * \par Expected results
 * - Generators 1 - 4, ADC1 5, I2C1 RX / TX 10 / 11, SPI1 RX / TX 16 / 17, TIM1 CH1 20,
 *   TIM1 UP 25, TIM3 CH1 32, TIM16 CH1 44, TIM17 UP 49, USART1 RX / TX 50 / 51,
 *   USART2 RX / TX 52 / 53.
 */
void Ut_Dma_Req_Identification_MatchesReferenceManual( void )
{
    TEST_ASSERT_EQUAL_UINT32( 0u,  (uint32_t)DMA_REQ_MEM2MEM );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_GENERATOR0, (uint32_t)DMA_REQ_GENERATOR0 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_GENERATOR3, (uint32_t)DMA_REQ_GENERATOR3 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_ADC1, (uint32_t)DMA_REQ_ADC1 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_I2C1_RX, (uint32_t)DMA_REQ_I2C1_RX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_I2C1_TX, (uint32_t)DMA_REQ_I2C1_TX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_SPI1_RX, (uint32_t)DMA_REQ_SPI1_RX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_SPI1_TX, (uint32_t)DMA_REQ_SPI1_TX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_TIM1_CH1, (uint32_t)DMA_REQ_TIM1_CH1 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_TIM1_UP, (uint32_t)DMA_REQ_TIM1_UP );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_TIM3_CH1, (uint32_t)DMA_REQ_TIM3_CH1 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_TIM16_CH1, (uint32_t)DMA_REQ_TIM16_CH1 );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_TIM17_UP, (uint32_t)DMA_REQ_TIM17_UP );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_USART1_RX, (uint32_t)DMA_REQ_USART1_RX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_USART1_TX, (uint32_t)DMA_REQ_USART1_TX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_USART2_RX, (uint32_t)DMA_REQ_USART2_RX );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_REQ_ID_USART2_TX, (uint32_t)DMA_REQ_USART2_TX );
}


/**
 * \brief   Channel priority is written to PL and read back.
 *
 * \par Expected results
 * - PL holds 0 - 3 for low - very high priority, getter returns priority.
 * - DMA_PRIORITY_CNT is rejected.
 */
void Ut_Dma_Set_Priority_AllLevels_RoundTrip( void )
{
    dma_Priority_t              priority   = DMA_PRIORITY_LOW;
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_2 );

    for( uint32_t level = 0u; DMA_PRIORITY_CNT > level; level++ )
    {
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_Priority( DMA_PERIPH_1, DMA_CHANNEL_2, (dma_Priority_t)level ) );
        TEST_ASSERT_EQUAL_HEX32( level << DMA_CCR_PL_Pos, channelReg->CCR );
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_Priority( DMA_PERIPH_1, DMA_CHANNEL_2, &priority ) );
        TEST_ASSERT_EQUAL( level, priority );
    }

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Priority( DMA_PERIPH_1, DMA_CHANNEL_2, DMA_PRIORITY_CNT ) );
}


/**
 * \brief   Configuration of enabled channel is rejected.
 *
 * \details Channel configuration registers are write protected by hardware
 *          while EN is set.
 *
 * \par Expected results
 * - All configuration setters return DMA_REQUEST_ERROR.
 * - CCR, CPAR, CMAR, CNDTR and DMAMUX1 channel are not changed.
 */
void Ut_Dma_Set_Configuration_ChannelEnabled_ReturnsError( void )
{
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_1 );

    channelReg->CCR = DMA_CCR_EN;

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Direction( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_DIR_MEMORY_TO_PERIPH ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_TRANSFER_MODE_CIRCULAR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeriphAddr( DMA_PERIPH_1, DMA_CHANNEL_1, TEST_DMA_PERIPH_ADDR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_MemoryAddr( DMA_PERIPH_1, DMA_CHANNEL_1, TEST_DMA_MEMORY_ADDR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeriphAddrIncrement( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_PERIPH_ADDR_INCREMENT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_MemoryAddrIncrement( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_MEMORY_ADDR_INCREMENT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeriphTransferSize( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_TRANSFER_SIZE_32BIT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_MemoryTransferSize( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_TRANSFER_SIZE_32BIT ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_DataCount( DMA_PERIPH_1, DMA_CHANNEL_1, TEST_DMA_DATA_COUNT_OTHER ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeripheralRequest( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_REQ_USART1_RX ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Priority( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_PRIORITY_HIGH ) );

    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_EN, channelReg->CCR );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CPAR );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CMAR );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CNDTR );
    TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_MuxReg( DMA_CHANNEL_1 )->CCR );
}


/**
 * \brief   All functions reject invalid DMA peripheral and channel.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR for DMA_PERIPH_CNT and DMA_CHANNEL_CNT, registers of all
 *   channels and DMAMUX1 channels are not changed.
 */
void Ut_Dma_InvalidIdentifiers_ReturnError( void )
{
    static const dma_PeriphId_t  busLut[]     = { DMA_PERIPH_CNT, DMA_PERIPH_1 };
    static const dma_ChannelId_t channelLut[] = { DMA_CHANNEL_1, DMA_CHANNEL_CNT };

    dma_FunctionState_t state       = DMA_FUNCTION_INACTIVE;
    dma_Direction_t     direction   = DMA_DIR_PERIPH_TO_MEMORY;
    dma_TransferMode_t  mode        = DMA_TRANSFER_MODE_NORMAL;
    dma_PeriphAddr_t    periphAddr  = 0u;
    dma_MemoryAddr_t    memoryAddr  = 0u;
    dma_PeriphAddrInc_t periphInc   = DMA_PERIPH_ADDR_STATIC;
    dma_MemoryAddrInc_t memoryInc   = DMA_MEMORY_ADDR_STATIC;
    dma_TransferSize_t  size        = DMA_TRANSFER_SIZE_8BIT;
    dma_DataCount_t     dataCount   = 0u;
    dma_PeriphReqId_t   requestId   = DMA_REQ_MEM2MEM;
    dma_Priority_t      priority    = DMA_PRIORITY_LOW;
    dma_IsrCallback_t   callback    = DMA_NULL_PTR;

    for( uint32_t idx = 0u; TEST_DMA_ARRAY_CNT( busLut ) > idx; idx++ )
    {
        dma_PeriphId_t  bus     = busLut[ idx ];
        dma_ChannelId_t channel = channelLut[ idx ];

        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferState( bus, channel, &state ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_ChannelActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_ChannelInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_ChannelState( bus, channel, &state ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Direction( bus, channel, DMA_DIR_MEMORY_TO_PERIPH ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_Direction( bus, channel, &direction ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferMode( bus, channel, DMA_TRANSFER_MODE_CIRCULAR ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferMode( bus, channel, &mode ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeriphAddr( bus, channel, TEST_DMA_PERIPH_ADDR ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphAddr( bus, channel, &periphAddr ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_MemoryAddr( bus, channel, TEST_DMA_MEMORY_ADDR ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryAddr( bus, channel, &memoryAddr ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeriphAddrIncrement( bus, channel, DMA_PERIPH_ADDR_INCREMENT ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphAddrIncrement( bus, channel, &periphInc ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_MemoryAddrIncrement( bus, channel, DMA_MEMORY_ADDR_INCREMENT ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryAddrIncrement( bus, channel, &memoryInc ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeriphTransferSize( bus, channel, DMA_TRANSFER_SIZE_16BIT ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphTransferSize( bus, channel, &size ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_MemoryTransferSize( bus, channel, DMA_TRANSFER_SIZE_16BIT ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryTransferSize( bus, channel, &size ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_DataCount( bus, channel, 1u ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_DataCount( bus, channel, &dataCount ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_PeripheralRequest( bus, channel, DMA_REQ_USART1_TX ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeripheralRequest( bus, channel, &requestId ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Priority( bus, channel, DMA_PRIORITY_HIGH ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_Priority( bus, channel, &priority ) );

        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_InterruptActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_InterruptInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferCompleteIrqActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferCompleteIrqInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_HalfTransferIrqActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_HalfTransferIrqInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferErrorIrqActive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferErrorIrqInactive( bus, channel ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                           Dma_Set_TransferCompleteIsrHandler( bus, channel, UtDma_TransferCompleteCallback ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferCompleteIsrHandler( bus, channel, &callback ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                           Dma_Set_HalfTransferIsrHandler( bus, channel, UtDma_HalfTransferCallback ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_HalfTransferIsrHandler( bus, channel, &callback ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                           Dma_Set_TransferErrorIsrHandler( bus, channel, UtDma_TransferErrorCallback ) );
        TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferErrorIsrHandler( bus, channel, &callback ) );
    }

    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CCR );
        TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CPAR );
        TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CMAR );
        TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CNDTR );
        TEST_ASSERT_EQUAL_HEX32( 0u, UtDma_Get_MuxReg( (dma_ChannelId_t)channelIdx )->CCR );
    }
}


/**
 * \brief   Getters reject null pointer.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned.
 */
void Ut_Dma_Getters_NullPointer_ReturnError( void )
{
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferState( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_ChannelState( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_Direction( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferMode( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphAddr( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryAddr( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphAddrIncrement( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryAddrIncrement( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeriphTransferSize( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_MemoryTransferSize( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_DataCount( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_PeripheralRequest( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_Priority( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Get_TransferErrorIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR ) );
}

/* ============================== INTERRUPTS ================================ */

/**
 * \brief   Dma_Set_InterruptActive() registers vector handler and enables IRQ.
 *
 * \details Every channel of DMA1.
 *
 * \par Expected results
 * - Handler and activation of the NVIC vector of the channel, DMA_REQUEST_OK.
 * - Channels 2 and 3 use the same handler, channel 1 and channels 4 and above
 *   use different handlers.
 */
void Ut_Dma_Set_InterruptActive_EveryChannel_RegistersVectorHandler( void )
{
    nvic_IsrCallback_t channel1Handler  = UtDma_Capture_IsrHandler( DMA_CHANNEL_1 );
    nvic_IsrCallback_t channel2Handler  = UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );
    nvic_IsrCallback_t channel3Handler  = UtDma_Capture_IsrHandler( DMA_CHANNEL_3 );

    TEST_ASSERT_NOT_NULL( channel1Handler );
    TEST_ASSERT_EQUAL_PTR( channel2Handler, channel3Handler );
    TEST_ASSERT_TRUE( channel1Handler != channel2Handler );

#if defined(DMA1_Channel4)
    for( uint32_t channelIdx = (uint32_t)DMA_CHANNEL_4; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        nvic_IsrCallback_t highHandler = UtDma_Capture_IsrHandler( (dma_ChannelId_t)channelIdx );

        TEST_ASSERT_NOT_NULL( highHandler );
        TEST_ASSERT_TRUE( highHandler != channel1Handler );
        TEST_ASSERT_TRUE( highHandler != channel2Handler );
    }
#endif
}


/**
 * \brief   Dma_Set_InterruptActive() reports NVIC error.
 *
 * \details Last channel of DMA1, NVIC vector activation fails.
 *
 * \par Expected results
 * - DMA_REQUEST_ERROR is returned.
 */
void Ut_Dma_Set_InterruptActive_NvicError_ReturnsError( void )
{
    Nvic_Set_PeriphIrq_Handler_ExpectAndReturn( utDma_IrqLut[ TEST_DMA_LAST_CHANNEL ], DMA_NULL_PTR, NVIC_REQUEST_OK );
    Nvic_Set_PeriphIrq_Handler_IgnoreArg_irqHandler();
    Nvic_Set_PeriphIrq_Active_ExpectAndReturn( utDma_IrqLut[ TEST_DMA_LAST_CHANNEL ], NVIC_REQUEST_ERROR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_InterruptActive( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL ) );
}


/**
 * \brief   Dma_Set_InterruptInactive() disables vector of the channel.
 *
 * \par Expected results
 * - Nvic_Set_PeriphIrq_Inactive( NVIC_PERIPH_IRQ_DMA1_CHANNEL1 ), DMA_REQUEST_OK.
 * - NVIC error is reported as DMA_REQUEST_ERROR.
 */
void Ut_Dma_Set_InterruptInactive_DisablesIrq( void )
{
    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( NVIC_PERIPH_IRQ_DMA1_CHANNEL1, NVIC_REQUEST_OK );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_1 ) );

    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( NVIC_PERIPH_IRQ_DMA1_CHANNEL1, NVIC_REQUEST_ERROR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_1 ) );
}


/**
 * \brief   Vector shared by DMA1 channels 2 and 3 is disabled with the last channel.
 *
 * \details Interrupt of channels 2 and 3 is activated, then deactivated one by one.
 *
 * \par Expected results
 * - Deactivation of channel 2: vector stays enabled (NVIC not called), DMA_REQUEST_OK.
 * - Deactivation of channel 3: Nvic_Set_PeriphIrq_Inactive( DMA1_CHANNEL2_3 ).
 * - Activation of channel 3 again keeps the vector enabled after the channel 2
 *   deactivation (reverse order).
 */
void Ut_Dma_Set_InterruptInactive_SharedVector23_DisabledWithLastChannel( void )
{
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_3 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );

    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3, NVIC_REQUEST_OK );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );

    /* Reverse order */
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_3 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );

    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3, NVIC_REQUEST_OK );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );
}


/**
 * \brief   Vector shared by DMA1 channels 4 and above (and DMAMUX1) is disabled with the last channel.
 *
 * \details Interrupt of the first and the last channel of the vector is activated
 *          (channels 4 and 5 on STM32C051 / C071, channels 4 and 7 on STM32C091 /
 *          C092), a channel of the other vectors is not affected. Ignored on
 *          devices with 3 channels.
 *
 * \par Expected results
 * - Deactivation of the first channel: vector stays enabled (NVIC not called).
 * - Deactivation of the last channel: Nvic_Set_PeriphIrq_Inactive( vector ).
 */
void Ut_Dma_Set_InterruptInactive_SharedVector4Up_DisabledWithLastChannel( void )
{
#if defined(DMA1_Channel4)
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_4 );
    (void)UtDma_Capture_IsrHandler( TEST_DMA_LAST_CHANNEL );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_4 ) );

    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( TEST_DMA_IRQ_CH4_UP, NVIC_REQUEST_OK );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL ) );
#else
    TEST_IGNORE_MESSAGE( "Device with 3 DMA channels: no shared DMAMUX1 vector with DMA channels" );
#endif
}


/**
 * \brief   Interrupt of a channel does not keep the vector of other channels enabled.
 *
 * \details Channel 1 interrupt is active, channel 2 is deactivated.
 *
 * \par Expected results
 * - Vector DMA1_CHANNEL2_3 is disabled (channel 1 has its own vector).
 */
void Ut_Dma_Set_InterruptInactive_OtherVector_DoesNotKeepVector( void )
{
    (void)UtDma_Capture_IsrHandler( DMA_CHANNEL_1 );

    Nvic_Set_PeriphIrq_Inactive_ExpectAndReturn( NVIC_PERIPH_IRQ_DMA1_CHANNEL2_3, NVIC_REQUEST_OK );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( DMA_PERIPH_1, DMA_CHANNEL_2 ) );
}


/**
 * \brief   Interrupt enable functions control TCIE, HTIE and TEIE.
 *
 * \par Expected results
 * - Each function sets or clears its own bit in CCR only.
 */
void Ut_Dma_Set_IrqEnable_ControlsInterruptBits( void )
{
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_3 );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TCIE, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_HalfTransferIrqActive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TCIE | DMA_CCR_HTIE, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferErrorIrqActive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TCIE | DMA_CCR_HTIE | DMA_CCR_TEIE, channelReg->CCR );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_HTIE | DMA_CCR_TEIE, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_HalfTransferIrqInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( DMA_CCR_TEIE, channelReg->CCR );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferErrorIrqInactive( DMA_PERIPH_1, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL_HEX32( 0u, channelReg->CCR );
}


/**
 * \brief   Callbacks are stored and returned.
 *
 * \par Expected results
 * - Getters return callbacks set by setters, null pointer clears callback.
 */
void Ut_Dma_Set_IsrHandlers_RoundTrip( void )
{
    dma_IsrCallback_t callback = DMA_NULL_PTR;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1,
                                                           DMA_CHANNEL_3,
                                                           UtDma_TransferCompleteCallback ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, UtDma_HalfTransferCallback ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_TransferErrorIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, UtDma_TransferErrorCallback ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_TransferCompleteCallback, callback );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_HalfTransferCallback, callback );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferErrorIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, &callback ) );
    TEST_ASSERT_EQUAL_PTR( UtDma_TransferErrorCallback, callback );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, DMA_NULL_PTR ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, &callback ) );
    TEST_ASSERT_NULL( callback );
}


/**
 * \brief   Vector interrupt handler executes half transfer before transfer
 *          complete callback.
 *
 * \details DMA1 channel 2 (flag offset 4), HTIE and TCIE enabled, GIF2, HTIF2 and
 *          TCIF2 active.
 *
 * \par Expected results
 * - Half transfer callback executed first, then transfer complete callback.
 * - Transfer error callback is not executed.
 * - Last write to IFCR clears TCIF2 only.
 */
void Ut_Dma_Isr_HalfAndComplete_CallbacksInOrder( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferCompleteCallback );
    (void)Dma_Set_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_HalfTransferCallback );
    (void)Dma_Set_TransferErrorIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferErrorCallback );

    UtDma_Get_ChannelReg( DMA_CHANNEL_2 )->CCR = DMA_CCR_EN | DMA_CCR_HTIE | DMA_CCR_TCIE;
    DMA1->ISR = DMA_ISR_GIF2 | DMA_ISR_HTIF2 | DMA_ISR_TCIF2;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 1u, utDma_HalfTransferSeq );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_SEQ_SECOND, utDma_TransferCompleteSeq );
    TEST_ASSERT_EQUAL_UINT32( 0u, utDma_TransferErrorSeq );
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTCIF2, DMA1->IFCR );
}


/**
 * \brief   Vector interrupt handler never clears the global flag of the active channel.
 *
 * \details DMA1 channel 3 enabled with TCIE, GIF3 and TCIF3 active, then TEIE with
 *          GIF3 and TEIF3 active.
 *
 * \note    The STM32C0 errata sheet was not available. The behavior of the STM32G4
 *          module (ES0430 2.3.1 "DMA disable failure and error flag omission upon
 *          simultaneous transfer error and global flag clear", AB#697) is kept as the
 *          conservative one: the handler clears the specific flags (CTCIFx, CHTIFx,
 *          CTEIFx) only.
 *
 * \par Expected results
 * - IFCR written with CTCIF3, then CTEIF3 - CGIF3 never written.
 */
void Ut_Dma_Isr_ActiveChannel_GlobalFlagNotCleared( void )
{
    nvic_IsrCallback_t          isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_3 );
    DMA_Channel_TypeDef * const channelReg = UtDma_Get_ChannelReg( DMA_CHANNEL_3 );

    channelReg->CCR = DMA_CCR_EN | DMA_CCR_TCIE;
    DMA1->ISR       = DMA_ISR_GIF3 | DMA_ISR_TCIF3;
    isrHandler();
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTCIF3, DMA1->IFCR );

    channelReg->CCR = DMA_CCR_EN | DMA_CCR_TEIE;
    DMA1->ISR       = DMA_ISR_GIF3 | DMA_ISR_TEIF3;
    isrHandler();
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTEIF3, DMA1->IFCR );
}


/**
 * \brief   Vector interrupt handler ignores flags of disabled interrupts.
 *
 * \details All flags of DMA1 channel 2 are active, no interrupt is enabled.
 *
 * \par Expected results
 * - No callback executed, no flag cleared.
 */
void Ut_Dma_Isr_InterruptsDisabled_NoCallback( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferCompleteCallback );
    (void)Dma_Set_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_HalfTransferCallback );
    (void)Dma_Set_TransferErrorIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferErrorCallback );

    DMA1->ISR = DMA_ISR_GIF2 | DMA_ISR_HTIF2 | DMA_ISR_TCIF2 | DMA_ISR_TEIF2;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 0u, utDma_CallbackCnt );
    TEST_ASSERT_EQUAL_HEX32( 0u, DMA1->IFCR );
}


/**
 * \brief   Vector interrupt handler processes transfer error of the last channel.
 *
 * \details Last channel of DMA1, TEIE and TCIE enabled, TEIF active. Transfer complete
 *          flag of channel 1 (own vector) is active too and its interrupt is enabled.
 *
 * \par Expected results
 * - Transfer error callback executed only.
 * - IFCR clears TEIF of the channel only, channel 1 is not served by the handler.
 */
void Ut_Dma_Isr_TransferError_CallbackAndClear( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( TEST_DMA_LAST_CHANNEL );
    const uint32_t     flagShift  = (uint32_t)TEST_DMA_LAST_CHANNEL * TEST_DMA_FLAG_SHIFT;

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, UtDma_TransferCompleteCallback );
    (void)Dma_Set_TransferErrorIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, UtDma_TransferErrorCallback );
    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1, UtDma_TransferCompleteCallback );

    UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL )->CCR = DMA_CCR_TEIE | DMA_CCR_TCIE;
    UtDma_Get_ChannelReg( DMA_CHANNEL_1 )->CCR                    = DMA_CCR_TCIE;
    DMA1->ISR = ( ( DMA_ISR_GIF1 | DMA_ISR_TEIF1 ) << flagShift ) | DMA_ISR_TCIF1;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 1u, utDma_TransferErrorSeq );
    TEST_ASSERT_EQUAL_UINT32( 0u, utDma_TransferCompleteSeq );
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTEIF1 << flagShift, DMA1->IFCR );
}


/**
 * \brief   Vector interrupt handler clears flag without configured callback.
 *
 * \details DMA1 channel 1, TCIE enabled, TCIF1 active, callback is null.
 *
 * \par Expected results
 * - No callback executed, TCIF1 cleared.
 */
void Ut_Dma_Isr_NoCallback_ClearsFlag( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_1 );

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_1, DMA_NULL_PTR );

    UtDma_Get_ChannelReg( DMA_CHANNEL_1 )->CCR = DMA_CCR_TCIE;
    DMA1->ISR = DMA_ISR_TCIF1;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 0u, utDma_CallbackCnt );
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTCIF1, DMA1->IFCR );
}


/**
 * \brief   Handler of the shared vector serves both channels 2 and 3.
 *
 * \details Channel 2: TCIE, transfer complete callback, TCIF2 active. Channel 3:
 *          HTIE, half transfer callback, HTIF3 active. One call of the handler.
 *
 * \par Expected results
 * - Transfer complete callback of channel 2 executed first, then half transfer
 *   callback of channel 3.
 * - Last write to IFCR clears HTIF3.
 */
void Ut_Dma_Isr_SharedVector23_ServesBothChannels( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_2 );

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferCompleteCallback );
    (void)Dma_Set_HalfTransferIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_3, UtDma_HalfTransferCallback );

    UtDma_Get_ChannelReg( DMA_CHANNEL_2 )->CCR = DMA_CCR_TCIE;
    UtDma_Get_ChannelReg( DMA_CHANNEL_3 )->CCR = DMA_CCR_HTIE;
    DMA1->ISR = DMA_ISR_TCIF2 | DMA_ISR_HTIF3;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 1u, utDma_TransferCompleteSeq );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_SEQ_SECOND, utDma_HalfTransferSeq );
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CHTIF3, DMA1->IFCR );
}


/**
 * \brief   Handler of the vector shared with DMAMUX1 serves all channels 4 and above.
 *
 * \details First channel of the vector (channel 4): TCIE, transfer complete callback,
 *          TCIF4 active. Last channel (5 or 7): TEIE, transfer error callback, TEIF
 *          active. One call of the handler. Ignored on devices with 3 channels.
 *
 * \par Expected results
 * - Transfer complete callback of channel 4 executed, then transfer error callback
 *   of the last channel.
 * - Last write to IFCR clears TEIF of the last channel.
 */
void Ut_Dma_Isr_SharedVector4Up_ServesAllChannels( void )
{
#if defined(DMA1_Channel4)
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_4 );
    const uint32_t     flagShift  = (uint32_t)TEST_DMA_LAST_CHANNEL * TEST_DMA_FLAG_SHIFT;

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_4, UtDma_TransferCompleteCallback );
    (void)Dma_Set_TransferErrorIsrHandler( DMA_PERIPH_1, TEST_DMA_LAST_CHANNEL, UtDma_TransferErrorCallback );

    UtDma_Get_ChannelReg( DMA_CHANNEL_4 )->CCR                    = DMA_CCR_TCIE;
    UtDma_Get_ChannelReg( TEST_DMA_LAST_CHANNEL )->CCR = DMA_CCR_TEIE;
    DMA1->ISR = DMA_ISR_TCIF4 | ( DMA_ISR_TEIF1 << flagShift );

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 1u, utDma_TransferCompleteSeq );
    TEST_ASSERT_EQUAL_UINT32( TEST_DMA_SEQ_SECOND, utDma_TransferErrorSeq );
    TEST_ASSERT_EQUAL_HEX32( DMA_IFCR_CTEIF1 << flagShift, DMA1->IFCR );
#else
    TEST_IGNORE_MESSAGE( "Device with 3 DMA channels: no shared DMAMUX1 vector with DMA channels" );
#endif
}


/**
 * \brief   Handler of a vector does not serve channels of other vectors.
 *
 * \details Handler of channel 1 is called while channel 2 has TCIE enabled, a
 *          callback and TCIF2 active.
 *
 * \par Expected results
 * - Callback of channel 2 is not executed, no flag cleared.
 */
void Ut_Dma_Isr_OtherVector_ChannelNotServed( void )
{
    nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( DMA_CHANNEL_1 );

    (void)Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1, DMA_CHANNEL_2, UtDma_TransferCompleteCallback );

    UtDma_Get_ChannelReg( DMA_CHANNEL_2 )->CCR = DMA_CCR_TCIE;
    DMA1->ISR = DMA_ISR_TCIF2;

    isrHandler();

    TEST_ASSERT_EQUAL_UINT32( 0u, utDma_CallbackCnt );
    TEST_ASSERT_EQUAL_HEX32( 0u, DMA1->IFCR );
}


/**
 * \brief   Interrupt handler of every channel processes the flags of its own channel.
 *
 * \details For every channel of DMA1: interrupt handler registered by
 *          Dma_Set_InterruptActive() is captured, TCIE and transfer complete callback of the
 *          channel are set, TCIF of the channel is active, the handler is called.
 *
 * \par Expected results
 * - Transfer complete callback executed once per channel.
 * - CTCIF of the channel written to IFCR.
 */
void Ut_Dma_Isr_EveryChannel_OwnFlagsProcessed( void )
{
    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        const dma_ChannelId_t    dmaChannel = (dma_ChannelId_t)channelIdx;
        const uint32_t           tcFlag     = DMA_ISR_TCIF1 << ( channelIdx * TEST_DMA_FLAG_SHIFT );
        const nvic_IsrCallback_t isrHandler = UtDma_Capture_IsrHandler( dmaChannel );

        TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                           Dma_Set_TransferCompleteIsrHandler( DMA_PERIPH_1,
                                                               dmaChannel,
                                                               UtDma_TransferCompleteCallback ) );

        utDma_CallbackCnt         = 0u;
        utDma_TransferCompleteSeq = 0u;
        DMA1->ISR                 = tcFlag;
        DMA1->IFCR                = 0u;
        UtDma_Get_ChannelReg( (dma_ChannelId_t)channelIdx )->CCR = DMA_CCR_TCIE;

        isrHandler();

        TEST_ASSERT_EQUAL_UINT32_MESSAGE( 1u, utDma_TransferCompleteSeq, "Transfer complete callback of the channel" );
        TEST_ASSERT_EQUAL_HEX32( tcFlag, DMA1->IFCR );
    }
}

/* ========================== LOCAL FUNCTIONS =============================== */

/**
 * \brief Returns registers of DMA1 channel (calculated independently of the module).
 *
 * \param dmaChannel [in]: DMA channel ID
 * \return Channel registers
 */
static DMA_Channel_TypeDef * UtDma_Get_ChannelReg( dma_ChannelId_t dmaChannel )
{
    return ( (DMA_Channel_TypeDef *)( DMA1_Channel1_BASE + ( (uint32_t)dmaChannel * TEST_DMA_CHANNEL_REG_SIZE ) ) );
}


/**
 * \brief Returns DMAMUX1 channel registers serving the DMA1 channel (CMSIS register
 *        map - DMAMUX1 channel n - 1 serves DMA1 channel n).
 *
 * \param dmaChannel [in]: DMA channel ID
 * \return DMAMUX1 channel registers
 */
static DMAMUX_Channel_TypeDef * UtDma_Get_MuxReg( dma_ChannelId_t dmaChannel )
{
    return ( (DMAMUX_Channel_TypeDef *)( DMAMUX1_Channel0_BASE + ( (uint32_t)dmaChannel * TEST_DMA_MUX_REG_SIZE ) ) );
}


/**
 * \brief Expects read of clock state returning given state.
 *
 * \param periphId   [in]: RCC peripheral (DMA1)
 * \param clockState [in]: Reported clock state
 */
static void UtDma_Expect_ClockState( rcc_PeriphId_t periphId, rcc_FunctionState_t clockState )
{
    static rcc_FunctionState_t reportedState = RCC_FUNCTION_INACTIVE;

    reportedState = clockState;

    Rcc_Get_PeriphState_ExpectAndReturn( periphId, DMA_NULL_PTR, RCC_REQUEST_OK );
    Rcc_Get_PeriphState_IgnoreArg_funcState();
    Rcc_Get_PeriphState_ReturnThruPtr_funcState( &reportedState );
}


/**
 * \brief Expects activation of inactive clock.
 *
 * \param periphId [in]: RCC peripheral (DMA1)
 */
static void UtDma_Expect_ClockActivation( rcc_PeriphId_t periphId )
{
    UtDma_Expect_ClockState( periphId, RCC_FUNCTION_INACTIVE );
    Rcc_Set_PeriphActive_ExpectAndReturn( periphId, RCC_REQUEST_OK );
}


/**
 * \brief Makes one parameter of the configuration invalid.
 *
 * \param dmaConfig [in/out]: Configuration to change
 * \param paramIdx      [in]: Parameter to make invalid
 */
static void UtDma_Set_InvalidParameter( dma_ConfigStruct_t * const dmaConfig, utDma_Param_t paramIdx )
{
    if( UTDMA_PARAM_REQUEST == paramIdx )
    {
        dmaConfig->PeripheralReqId = (dma_PeriphReqId_t)( DMAMUX_CxCR_DMAREQ_ID + 1u );
    }
    else if( UTDMA_PARAM_MODE == paramIdx )
    {
        dmaConfig->TransferMode = (dma_TransferMode_t)DMA_CCR_EN;
    }
    else if( UTDMA_PARAM_DIRECTION == paramIdx )
    {
        dmaConfig->Direction = (dma_Direction_t)DMA_CCR_EN;
    }
    else if( UTDMA_PARAM_PRIORITY == paramIdx )
    {
        dmaConfig->Priority = DMA_PRIORITY_CNT;
    }
    else if( UTDMA_PARAM_PERIPH_INC == paramIdx )
    {
        dmaConfig->PeriphAddrIncrement = (dma_PeriphAddrInc_t)DMA_CCR_EN;
    }
    else if( UTDMA_PARAM_MEMORY_INC == paramIdx )
    {
        dmaConfig->MemoryAddrIncrement = (dma_MemoryAddrInc_t)DMA_CCR_EN;
    }
    else if( UTDMA_PARAM_PERIPH_SIZE == paramIdx )
    {
        dmaConfig->PeriphTransferSize = DMA_TRANSFER_SIZE_CNT;
    }
    else
    {
        dmaConfig->MemoryTransferSize = DMA_TRANSFER_SIZE_CNT;
    }
}


/**
 * \brief Activates interrupt of the channel and returns handler registered to NVIC.
 *
 * \param dmaChannel [in]: DMA channel ID
 * \return Interrupt handler of the vector of the channel
 */
static nvic_IsrCallback_t UtDma_Capture_IsrHandler( dma_ChannelId_t dmaChannel )
{
    utDma_CapturedIsr = DMA_NULL_PTR;

    Nvic_Set_PeriphIrq_Handler_ExpectAndReturn( utDma_IrqLut[ dmaChannel ], DMA_NULL_PTR, NVIC_REQUEST_OK );
    Nvic_Set_PeriphIrq_Handler_IgnoreArg_irqHandler();
    Nvic_Set_PeriphIrq_Handler_AddCallback( UtDma_Nvic_HandlerCallback );
    Nvic_Set_PeriphIrq_Active_ExpectAndReturn( utDma_IrqLut[ dmaChannel ], NVIC_REQUEST_OK );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( DMA_PERIPH_1, dmaChannel ) );
    TEST_ASSERT_NOT_NULL( utDma_CapturedIsr );

    return ( utDma_CapturedIsr );
}


/**
 * \brief NVIC mock callback storing registered interrupt handler.
 */
static nvic_RequestState_t UtDma_Nvic_HandlerCallback( nvic_PeriphIrqList_t irqId,
                                                       const nvic_IsrCallback_t irqHandler,
                                                       int cmockNumCalls )
{
    (void)irqId;
    (void)cmockNumCalls;

    utDma_CapturedIsr = irqHandler;

    return ( NVIC_REQUEST_OK );
}


/** \brief Transfer complete callback recording execution sequence */
static void UtDma_TransferCompleteCallback( void )
{
    utDma_TransferCompleteSeq = ++utDma_CallbackCnt;
}


/** \brief Half transfer callback recording execution sequence */
static void UtDma_HalfTransferCallback( void )
{
    utDma_HalfTransferSeq = ++utDma_CallbackCnt;
}


/** \brief Transfer error callback recording execution sequence */
static void UtDma_TransferErrorCallback( void )
{
    utDma_TransferErrorSeq = ++utDma_CallbackCnt;
}
