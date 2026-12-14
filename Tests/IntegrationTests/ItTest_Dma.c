/**
 * \author Mr.Nobody
 * \file ItTest_Dma.c
 * \ingroup Dma
 * \brief Integration tests of Direct Memory Access (DMA) module on target.
 *
 * Dma module runs on the MCU together with real RCC and NVIC modules and
 * hardware. Tests verify behavior which cannot be verified by unit tests
 * (emulated registers): clock activation, real memory to memory transfers on
 * DMA1, data width conversion, end of transfer, interrupts and callbacks of the
 * separate and of the shared NVIC vectors, transfer error, abort of running
 * transfer and request routing of DMAMUX1.
 *
 * All transfers are memory to memory, no board resources are used.
 *
 * \note STM32C0 channel stays enabled after the end of a normal mode transfer
 *       (only CNDTR reaches 0) - end of transfer is detected by the remaining
 *       data count. Transfer error disables the channel by hardware.
 * \note The tests are only compiled and linked for STM32C0 (no board in the
 *       inventory), they were never run on hardware. Tests of the channels 4 and
 *       above are ignored on the devices with 3 channels.
 */

/* ============================= INCLUDES =================================== */
#include "unity.h"                          /* Unity testing framework        */
#include "IntegrationTesting.h"             /* Integration testing on target  */
#include "Dma_Port.h"                       /* Module under test              */
#include "Rcc_Port.h"                       /* DMA clock state verification   */
#include "Stm32_dmamux.h"                   /* DMAMUX1 registers              */
/* ============================= TYPEDEFS =================================== */

/* ======================= FORWARD DECLARATIONS ============================= */

static void ItDma_Get_M2mConfig             ( dma_ConfigStruct_t * const dmaConfig,
                                              dma_ChannelId_t dmaChannel,
                                              const void* source,
                                              void* destination,
                                              dma_DataCount_t dataCount );
static void ItDma_WaitTransferComplete      ( dma_ChannelId_t dmaChannel );
static void ItDma_WaitCallback              ( volatile const uint32_t * const callbackSeq );
static void ItDma_TransferCompleteCallback  ( void );
static void ItDma_TransferComplete2Callback ( void );
static void ItDma_HalfTransferCallback      ( void );
static void ItDma_TransferErrorCallback     ( void );

/* ========================= SYMBOLIC CONSTANTS ============================= */

/** DMA peripheral used by the tests */
#define IT_DMA_PERIPH                       ( DMA_PERIPH_1 )

/** DMA channel used by the tests */
#define IT_DMA_CHANNEL                      ( DMA_CHANNEL_1 )

/** Count of words in transfer buffers */
#define IT_DMA_BUFFER_WORDS                 ( 64u )

/** Count of words transferred by one channel in the shared vector tests (half of the buffer) */
#define IT_DMA_HALF_BUFFER_WORDS            ( IT_DMA_BUFFER_WORDS / 2u )

/** Maximal count of polling loops until the transfer / callback is finished */
#define IT_DMA_WAIT_LOOPS                   ( 1000000u )

/** First pattern word of the source buffer */
#define IT_DMA_PATTERN_BASE                 ( 0xA5000000u )

/** Step of the pattern of the source buffer */
#define IT_DMA_PATTERN_STEP                 ( 0x00010203u )

/** Last channel of DMA1 of the device */
#define IT_DMA_LAST_CHANNEL                 ( (dma_ChannelId_t)( DMA_CHANNEL_CNT - 1u ) )

/**
 * Address not accessible by DMA - Cortex-M0+ System Control Space on the private
 * peripheral bus is connected to the core only (the DMA is not connected to it,
 * the access ends with a transfer error).
 */
#define IT_DMA_INACCESSIBLE_ADDR            ( 0xE000E000u )

/* ============================== MACROS ==================================== */

/* ========================== LOCAL VARIABLES =============================== */

/** Source buffer of the transfers */
static uint32_t itDma_Source[ IT_DMA_BUFFER_WORDS ];

/** Destination buffer of the transfers */
static uint32_t itDma_Destination[ IT_DMA_BUFFER_WORDS ];

/** Count of executed callbacks (sequence counter) */
static volatile uint32_t itDma_CallbackCnt = 0u;

/** Sequence number of transfer complete callback execution (0 - not executed) */
static volatile uint32_t itDma_TransferCompleteSeq = 0u;

/** Sequence number of the second transfer complete callback execution (0 - not executed) */
static volatile uint32_t itDma_TransferComplete2Seq = 0u;

/** Sequence number of half transfer callback execution (0 - not executed) */
static volatile uint32_t itDma_HalfTransferSeq = 0u;

/** Sequence number of transfer error callback execution (0 - not executed) */
static volatile uint32_t itDma_TransferErrorSeq = 0u;

/* ============================= TEST SETUP ================================= */

void setUp( void )
{
    for( uint32_t idx = 0u; IT_DMA_BUFFER_WORDS > idx; idx++ )
    {
        itDma_Source[ idx ]      = IT_DMA_PATTERN_BASE + ( idx * IT_DMA_PATTERN_STEP );
        itDma_Destination[ idx ] = 0u;
    }

    itDma_CallbackCnt          = 0u;
    itDma_TransferCompleteSeq  = 0u;
    itDma_TransferComplete2Seq = 0u;
    itDma_HalfTransferSeq      = 0u;
    itDma_TransferErrorSeq     = 0u;
}


void tearDown( void )
{
    for( uint32_t channelIdx = 0u; DMA_CHANNEL_CNT > channelIdx; channelIdx++ )
    {
        const dma_ChannelId_t dmaChannel = (dma_ChannelId_t)channelIdx;

        (void)Dma_Set_TransferInactive( IT_DMA_PERIPH, dmaChannel );
        (void)Dma_Set_InterruptInactive( IT_DMA_PERIPH, dmaChannel );
        (void)Dma_Set_TransferCompleteIrqInactive( IT_DMA_PERIPH, dmaChannel );
        (void)Dma_Set_HalfTransferIrqInactive( IT_DMA_PERIPH, dmaChannel );
        (void)Dma_Set_TransferErrorIrqInactive( IT_DMA_PERIPH, dmaChannel );
    }
}

/* =============================== TESTS ==================================== */

/*----------------------------- Initialization -------------------------------*/

/**
 * \brief   Dma_Init() activates the clock of DMA1 (and DMAMUX1).
 *
 * \details Initializes DMA1 channel 1 after reset (DMA1 clock inactive) and
 *          reads the RCC state of DMA1.
 *
 * \par Expected results
 * - DMA_REQUEST_OK, DMA1 clock (clocking also DMAMUX1) is active.
 * - Configured addresses and data count are read back.
 */
void It_Dma_Init_ClockInactive_ClockActivatedAndConfigReadBack( void )
{
    dma_ConfigStruct_t  dmaConfig;
    rcc_FunctionState_t clockState = RCC_FUNCTION_INACTIVE;
    dma_PeriphAddr_t    periphAddr = 0u;
    dma_MemoryAddr_t    memoryAddr = 0u;
    dma_DataCount_t     dataCount  = 0u;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL( RCC_REQUEST_OK, Rcc_Get_PeriphState( RCC_PERIPH_DMA1, &clockState ) );
    TEST_ASSERT_EQUAL( RCC_FUNCTION_ACTIVE, clockState );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeriphAddr( IT_DMA_PERIPH, IT_DMA_CHANNEL, &periphAddr ) );
    TEST_ASSERT_EQUAL_HEX32( (uint32_t)itDma_Source, periphAddr );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_MemoryAddr( IT_DMA_PERIPH, IT_DMA_CHANNEL, &memoryAddr ) );
    TEST_ASSERT_EQUAL_HEX32( (uint32_t)itDma_Destination, memoryAddr );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DataCount( IT_DMA_PERIPH, IT_DMA_CHANNEL, &dataCount ) );
    TEST_ASSERT_EQUAL_UINT32( IT_DMA_BUFFER_WORDS, dataCount );
}


/**
 * \brief   Peripheral request is routed by the DMAMUX1 channel of the DMA channel.
 *
 * \details USART1 TX request is set for the last DMA1 channel and read back,
 *          the DMAMUX1 register is read directly.
 *
 * \par Expected results
 * - DMA_REQUEST_OK, request read back.
 * - DMAREQ_ID of DMAMUX1 channel ( last DMA1 channel - 1 ) holds USART1 TX.
 */
void It_Dma_Set_PeripheralRequest_LastChannel_DmamuxChannelOfTheChannel( void )
{
    dma_ConfigStruct_t             dmaConfig;
    dma_PeriphReqId_t              requestId = DMA_REQ_MEM2MEM;
    const uint32_t                 muxSize   = DMAMUX1_Channel1_BASE - DMAMUX1_Channel0_BASE;
    DMAMUX_Channel_TypeDef * const muxReg    = (DMAMUX_Channel_TypeDef *)( DMAMUX1_Channel0_BASE +
                                               ( (uint32_t)IT_DMA_LAST_CHANNEL * muxSize ) );

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_LAST_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_PeripheralRequest( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL, DMA_REQ_USART1_TX ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeripheralRequest( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL, &requestId ) );
    TEST_ASSERT_EQUAL( DMA_REQ_USART1_TX, requestId );

    TEST_ASSERT_EQUAL_HEX32( LL_DMAMUX_REQ_USART1_TX, muxReg->CCR & DMAMUX_CxCR_DMAREQ_ID );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK,
                       Dma_Set_PeripheralRequest( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL, DMA_REQ_MEM2MEM ) );
}

/*------------------------------ Data transfers ------------------------------*/

/**
 * \brief   Memory to memory transfer of words on DMA1 copies the buffer.
 *
 * \details 64 words are transferred by polling, end of transfer is detected
 *          by remaining data count 0.
 *
 * \par Expected results
 * - Destination equals source, remaining data count is 0.
 */
void It_Dma_Transfer_MemToMemWords_BufferCopied( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    ItDma_WaitTransferComplete( IT_DMA_CHANNEL );

    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
}


/**
 * \brief   Memory to memory transfer works on the last channel of DMA1 as well.
 *
 * \details 64 words on the last DMA1 channel (3, 5 or 7 according to the device).
 *
 * \par Expected results
 * - Destination equals source, remaining data count is 0.
 */
void It_Dma_Transfer_LastChannelMemToMem_BufferCopied( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_LAST_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL ) );

    ItDma_WaitTransferComplete( IT_DMA_LAST_CHANNEL );

    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
}


/**
 * \brief   Bytes are zero extended to words.
 *
 * \details Source 8 bit, destination 32 bit, 32 data (count in source units).
 *          STM32C0 DMA has no FIFO - every byte is written as one word.
 *
 * \par Expected results
 * - Destination word n holds source byte n (upper bytes 0).
 * - Word behind the transferred data is not written.
 */
void It_Dma_Transfer_BytesToWords_ZeroExtended( void )
{
    dma_ConfigStruct_t   dmaConfig;
    const uint32_t       byteCnt     = IT_DMA_HALF_BUFFER_WORDS;
    const uint8_t* const sourceBytes = (const uint8_t*)itDma_Source;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, byteCnt );
    dmaConfig.PeriphTransferSize = DMA_TRANSFER_SIZE_8BIT;
    dmaConfig.MemoryTransferSize = DMA_TRANSFER_SIZE_32BIT;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    ItDma_WaitTransferComplete( IT_DMA_CHANNEL );

    for( uint32_t idx = 0u; byteCnt > idx; idx++ )
    {
        TEST_ASSERT_EQUAL_HEX32( (uint32_t)sourceBytes[ idx ], itDma_Destination[ idx ] );
    }

    TEST_ASSERT_EQUAL_HEX32( 0u, itDma_Destination[ byteCnt ] );
}


/**
 * \brief   Static source address fills destination with one value.
 *
 * \details Source address is not incremented, 16 bit transfers.
 *
 * \par Expected results
 * - All transferred half words of destination equal the first source half word.
 */
void It_Dma_Transfer_StaticSource_DestinationFilled( void )
{
    dma_ConfigStruct_t dmaConfig;
    const uint16_t*    source      = (const uint16_t*)itDma_Source;
    const uint16_t*    destination = (const uint16_t*)itDma_Destination;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    dmaConfig.PeriphAddrIncrement = DMA_PERIPH_ADDR_STATIC;
    dmaConfig.PeriphTransferSize  = DMA_TRANSFER_SIZE_16BIT;
    dmaConfig.MemoryTransferSize  = DMA_TRANSFER_SIZE_16BIT;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    ItDma_WaitTransferComplete( IT_DMA_CHANNEL );

    for( uint32_t idx = 0u; IT_DMA_BUFFER_WORDS > idx; idx++ )
    {
        TEST_ASSERT_EQUAL_HEX16( source[ 0u ], destination[ idx ] );
    }

    TEST_ASSERT_EQUAL_HEX16( 0u, destination[ IT_DMA_BUFFER_WORDS ] );
}


/**
 * \brief   Circular mode is refused in memory to memory direction.
 *
 * \details Memory to memory configuration with circular mode.
 *
 * \par Expected results
 * - Dma_Init() DMA_REQUEST_OK, Dma_Set_TransferActive() DMA_REQUEST_ERROR.
 * - Channel stays disabled, destination is not written.
 */
void It_Dma_Set_TransferActive_MemToMemCircular_Refused( void )
{
    dma_ConfigStruct_t  dmaConfig;
    dma_FunctionState_t state = DMA_FUNCTION_ACTIVE;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    dmaConfig.TransferMode = DMA_TRANSFER_MODE_CIRCULAR;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferState( IT_DMA_PERIPH, IT_DMA_CHANNEL, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_INACTIVE, state );
    TEST_ASSERT_EQUAL_HEX32( 0u, itDma_Destination[ 0u ] );
}

/*-------------------------------- Interrupts --------------------------------*/

/**
 * \brief   Transfer complete and half transfer interrupts execute callbacks.
 *
 * \details Channel 1 interrupt (own NVIC vector) is activated in NVIC, half
 *          transfer and transfer complete interrupts are enabled on the channel.
 *
 * \par Expected results
 * - Half transfer callback is executed before transfer complete callback.
 * - Transfer error callback is not executed, data are copied.
 */
void It_Dma_Interrupts_HalfAndComplete_CallbacksInOrder( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;
    dmaConfig.HalfTransferCallback     = ItDma_HalfTransferCallback;
    dmaConfig.TransferErrorCallback    = ItDma_TransferErrorCallback;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_HalfTransferIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferErrorIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    ItDma_WaitCallback( &itDma_TransferCompleteSeq );

    TEST_ASSERT_NOT_EQUAL( 0u, itDma_HalfTransferSeq );
    TEST_ASSERT_LESS_THAN_UINT32( itDma_TransferCompleteSeq, itDma_HalfTransferSeq );
    TEST_ASSERT_EQUAL_UINT32( 0u, itDma_TransferErrorSeq );
    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
}


/**
 * \brief   Channels 2 and 3 share one NVIC vector, both callbacks are executed.
 *
 * \details Two memory to memory transfers (first and second half of the buffer)
 *          on DMA1 channels 2 and 3 with the transfer complete interrupt, both
 *          channel interrupts are activated.
 *
 * \par Expected results
 * - Transfer complete callback of every channel is executed, both halves of the
 *   destination equal the source.
 */
void It_Dma_Interrupts_SharedVector23_BothChannelsCallbacks( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, DMA_CHANNEL_2, itDma_Source, itDma_Destination, IT_DMA_HALF_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    ItDma_Get_M2mConfig( &dmaConfig,
                         DMA_CHANNEL_3,
                         &itDma_Source[ IT_DMA_HALF_BUFFER_WORDS ],
                         &itDma_Destination[ IT_DMA_HALF_BUFFER_WORDS ],
                         IT_DMA_HALF_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferComplete2Callback;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );

    ItDma_WaitCallback( &itDma_TransferCompleteSeq );
    ItDma_WaitCallback( &itDma_TransferComplete2Seq );

    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
}


/**
 * \brief   Vector shared by channels 2 and 3 stays enabled after one channel is deactivated.
 *
 * \details Interrupt of channels 2 and 3 is activated, then the interrupt of
 *          channel 2 is deactivated. Memory to memory transfer on channel 3 with
 *          the transfer complete interrupt follows.
 *
 * \par Expected results
 * - Transfer complete callback of channel 3 is executed (the vector was not
 *   disabled), data are copied.
 */
void It_Dma_Set_InterruptInactive_SharedVector23_OtherChannelStillServed( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, DMA_CHANNEL_3, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, DMA_CHANNEL_2 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptInactive( IT_DMA_PERIPH, DMA_CHANNEL_2 ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, DMA_CHANNEL_3 ) );

    ItDma_WaitCallback( &itDma_TransferCompleteSeq );

    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
}


/**
 * \brief   Last DMA1 channel executes its callback by the vector shared with DMAMUX1.
 *
 * \details Memory to memory transfer on the last channel (5 or 7) with the
 *          transfer complete interrupt. Ignored on devices with 3 channels.
 *
 * \par Expected results
 * - Transfer complete callback is executed, data are copied.
 */
void It_Dma_Interrupts_VectorWithDmamux_LastChannelCallback( void )
{
#if defined(DMA1_Channel4)
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_LAST_CHANNEL, itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_LAST_CHANNEL ) );

    ItDma_WaitCallback( &itDma_TransferCompleteSeq );

    TEST_ASSERT_EQUAL_HEX32_ARRAY( itDma_Source, itDma_Destination, IT_DMA_BUFFER_WORDS );
#else
    TEST_IGNORE_MESSAGE( "Device with 3 DMA channels: no DMA1 channel on the DMAMUX1 vector" );
#endif
}


/**
 * \brief   Transfer from address not accessible by DMA is reported as error.
 *
 * \details Source is the System Control Space (private peripheral bus of the
 *          core). Interrupts are not enabled, transfer error flag stays active.
 *
 * \par Expected results
 * - Dma_Set_TransferActive() returns DMA_REQUEST_ERROR.
 * - Channel is disabled by hardware, destination is not written.
 */
void It_Dma_TransferError_InaccessibleSource_ActivationFails( void )
{
    dma_ConfigStruct_t  dmaConfig;
    dma_FunctionState_t state = DMA_FUNCTION_ACTIVE;

    ItDma_Get_M2mConfig( &dmaConfig,
                         IT_DMA_CHANNEL,
                         (const void*)IT_DMA_INACCESSIBLE_ADDR,
                         itDma_Destination,
                         IT_DMA_BUFFER_WORDS );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferState( IT_DMA_PERIPH, IT_DMA_CHANNEL, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_INACTIVE, state );
    TEST_ASSERT_EQUAL_HEX32( 0u, itDma_Destination[ 0u ] );
}


/**
 * \brief   Transfer error interrupt executes transfer error callback.
 *
 * \details Source is the System Control Space (not accessible by DMA), transfer
 *          error and transfer complete interrupts are enabled.
 *
 * \note    Return value of Dma_Set_TransferActive() is not checked - interrupt
 *          handler may clear transfer error flag before activation is verified.
 *
 * \par Expected results
 * - Transfer error callback is executed, transfer complete callback is not.
 */
void It_Dma_TransferError_Interrupt_ErrorCallback( void )
{
    dma_ConfigStruct_t dmaConfig;

    ItDma_Get_M2mConfig( &dmaConfig,
                         IT_DMA_CHANNEL,
                         (const void*)IT_DMA_INACCESSIBLE_ADDR,
                         itDma_Destination,
                         IT_DMA_BUFFER_WORDS );
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;
    dmaConfig.TransferErrorCallback    = ItDma_TransferErrorCallback;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferErrorIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    (void)Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL );

    ItDma_WaitCallback( &itDma_TransferErrorSeq );

    TEST_ASSERT_EQUAL_UINT32( 0u, itDma_TransferCompleteSeq );
}

/*--------------------------- Running transfer -------------------------------*/

/**
 * \brief   Running transfer is aborted without transfer complete callback.
 *
 * \details Long transfer (65535 words, static addresses) with transfer complete
 *          interrupt is started and immediately deactivated.
 *
 * \par Expected results
 * - Dma_Set_TransferInactive() returns DMA_REQUEST_OK, channel is disabled.
 * - Remaining data count is not 0 (transfer aborted).
 * - Transfer complete callback is not executed.
 */
void It_Dma_Set_TransferInactive_RunningTransfer_AbortedWithoutCallback( void )
{
    dma_ConfigStruct_t  dmaConfig;
    dma_FunctionState_t state     = DMA_FUNCTION_ACTIVE;
    dma_DataCount_t     dataCount = 0u;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, DMA_DATA_COUNT_MAX );
    dmaConfig.PeriphAddrIncrement      = DMA_PERIPH_ADDR_STATIC;
    dmaConfig.MemoryAddrIncrement      = DMA_MEMORY_ADDR_STATIC;
    dmaConfig.TransferCompleteCallback = ItDma_TransferCompleteCallback;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_InterruptActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferCompleteIrqActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferInactive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_TransferState( IT_DMA_PERIPH, IT_DMA_CHANNEL, &state ) );
    TEST_ASSERT_EQUAL( DMA_FUNCTION_INACTIVE, state );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DataCount( IT_DMA_PERIPH, IT_DMA_CHANNEL, &dataCount ) );
    TEST_ASSERT_NOT_EQUAL( 0u, dataCount );
    TEST_ASSERT_EQUAL_UINT32( 0u, itDma_TransferCompleteSeq );
}


/**
 * \brief   Configuration of running channel is rejected.
 *
 * \details Long transfer (65535 words, static addresses) is started, then
 *          addresses and data count are written.
 *
 * \par Expected results
 * - Setters return DMA_REQUEST_ERROR, configuration is not changed.
 */
void It_Dma_Set_Configuration_RunningTransfer_Rejected( void )
{
    dma_ConfigStruct_t dmaConfig;
    dma_PeriphAddr_t   periphAddr = 0u;

    ItDma_Get_M2mConfig( &dmaConfig, IT_DMA_CHANNEL, itDma_Source, itDma_Destination, DMA_DATA_COUNT_MAX );
    dmaConfig.PeriphAddrIncrement = DMA_PERIPH_ADDR_STATIC;
    dmaConfig.MemoryAddrIncrement = DMA_MEMORY_ADDR_STATIC;

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Init( &dmaConfig ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferActive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeriphAddr( IT_DMA_PERIPH, IT_DMA_CHANNEL, (uint32_t)itDma_Destination ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_DataCount( IT_DMA_PERIPH, IT_DMA_CHANNEL, 1u ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR, Dma_Set_Priority( IT_DMA_PERIPH, IT_DMA_CHANNEL, DMA_PRIORITY_LOW ) );
    TEST_ASSERT_EQUAL( DMA_REQUEST_ERROR,
                       Dma_Set_PeripheralRequest( IT_DMA_PERIPH, IT_DMA_CHANNEL, DMA_REQ_USART1_TX ) );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_PeriphAddr( IT_DMA_PERIPH, IT_DMA_CHANNEL, &periphAddr ) );
    TEST_ASSERT_EQUAL_HEX32( (uint32_t)itDma_Source, periphAddr );

    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Set_TransferInactive( IT_DMA_PERIPH, IT_DMA_CHANNEL ) );
}

/* ========================== LOCAL FUNCTIONS =============================== */

/**
 * \brief Fills configuration of memory to memory word transfer of a channel.
 *
 * \param dmaConfig   [out]: DMA configuration
 * \param dmaChannel   [in]: DMA channel
 * \param source       [in]: Source address
 * \param destination  [in]: Destination address
 * \param dataCount    [in]: Count of transferred data (source units)
 */
static void ItDma_Get_M2mConfig( dma_ConfigStruct_t * const dmaConfig,
                                 dma_ChannelId_t dmaChannel,
                                 const void* source,
                                 void* destination,
                                 dma_DataCount_t dataCount )
{
    TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DefaultConfig( dmaConfig ) );

    dmaConfig->DmaPeriphId         = IT_DMA_PERIPH;
    dmaConfig->DmaChannel          = dmaChannel;
    dmaConfig->Direction           = DMA_DIR_MEMORY_TO_MEMORY;
    dmaConfig->PeriphAddress       = (dma_PeriphAddr_t)source;
    dmaConfig->MemoryAddress       = (dma_MemoryAddr_t)destination;
    dmaConfig->PeriphAddrIncrement = DMA_PERIPH_ADDR_INCREMENT;
    dmaConfig->MemoryAddrIncrement = DMA_MEMORY_ADDR_INCREMENT;
    dmaConfig->PeriphTransferSize  = DMA_TRANSFER_SIZE_32BIT;
    dmaConfig->MemoryTransferSize  = DMA_TRANSFER_SIZE_32BIT;
    dmaConfig->DataCount           = dataCount;
    dmaConfig->PeripheralReqId     = DMA_REQ_MEM2MEM;
    dmaConfig->Priority            = DMA_PRIORITY_HIGH;
}


/**
 * \brief Waits until all data of the channel are transferred (remaining data
 *        count 0 - STM32C0 channel stays enabled in normal mode).
 *
 * \param dmaChannel [in]: DMA channel
 */
static void ItDma_WaitTransferComplete( dma_ChannelId_t dmaChannel )
{
    dma_DataCount_t dataCount = 1u;

    for( uint32_t loopCnt = 0u;
         ( 0u                != dataCount ) &&
         ( IT_DMA_WAIT_LOOPS >  loopCnt   );
         loopCnt++ )
    {
        TEST_ASSERT_EQUAL( DMA_REQUEST_OK, Dma_Get_DataCount( IT_DMA_PERIPH, dmaChannel, &dataCount ) );
    }

    TEST_ASSERT_EQUAL_UINT32_MESSAGE( 0u, dataCount, "Transfer not finished" );
}


/**
 * \brief Waits until the callback is executed.
 *
 * \param callbackSeq [in]: Sequence number of the callback (0 - not executed)
 */
static void ItDma_WaitCallback( volatile const uint32_t * const callbackSeq )
{
    for( uint32_t loopCnt = 0u;
         ( 0u                == *callbackSeq ) &&
         ( IT_DMA_WAIT_LOOPS >  loopCnt      );
         loopCnt++ )
    {
        /* Waiting for interrupt */
    }

    TEST_ASSERT_NOT_EQUAL_MESSAGE( 0u, *callbackSeq, "Callback not executed" );
}


/** \brief Transfer complete callback recording execution sequence */
static void ItDma_TransferCompleteCallback( void )
{
    itDma_TransferCompleteSeq = ++itDma_CallbackCnt;
}


/** \brief Second transfer complete callback recording execution sequence */
static void ItDma_TransferComplete2Callback( void )
{
    itDma_TransferComplete2Seq = ++itDma_CallbackCnt;
}


/** \brief Half transfer callback recording execution sequence */
static void ItDma_HalfTransferCallback( void )
{
    itDma_HalfTransferSeq = ++itDma_CallbackCnt;
}


/** \brief Transfer error callback recording execution sequence */
static void ItDma_TransferErrorCallback( void )
{
    itDma_TransferErrorSeq = ++itDma_CallbackCnt;
}
