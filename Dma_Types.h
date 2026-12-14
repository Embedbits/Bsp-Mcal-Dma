/**
 * \author Mr.Nobody
 * \defgroup Dma Dma
 * \brief Dma module
 */

/**
 * \author Mr.Nobody
 * \file Dma_Types.h
 * \ingroup Dma
 * \brief Dma module global types definition
 *
 * This file contains the types definitions used across the module and are
 * available for other modules through Port file.
 *
 * \note STM32C0 has one DMA peripheral (DMA1) with 3 channels (STM32C011, C031),
 *       5 channels (STM32C051, C071) or 7 channels (STM32C091, C092). Peripheral
 *       request of the channel (\ref dma_PeriphReqId_t) is routed by request
 *       multiplexer DMAMUX1, any request can be served by any channel (DMAMUX1
 *       channel n - 1 serves DMA1 channel n). DMAMUX request generator and
 *       synchronization are not used by the module.
 *
 */

#ifndef DMA_DMA_TYPES_H
#define DMA_DMA_TYPES_H
/* ============================== INCLUDES ================================== */
#include "stdint.h"                         /* Module types definition        */
#include "Stm32_dma.h"                      /* DMA Registers definitions      */
/* ========================== SYMBOLIC CONSTANTS ============================ */

/** Null pointer definition */
#define DMA_NULL_PTR                        ( ( void* ) 0u )

/** Maximal count of data transferred by one transfer (16 bit CNDTR register) */
#define DMA_DATA_COUNT_MAX                  ( 0xFFFFu )

/* ========================== EXPORTED MACROS =============================== */

/* ============================== TYPEDEFS ================================== */

/** \brief Type signaling major version of SW module */
typedef uint8_t dma_MajorVersion_t;


/** \brief Type signaling minor version of SW module */
typedef uint8_t dma_MinorVersion_t;


/** \brief Type signaling patch version of SW module */
typedef uint8_t dma_PatchVersion_t;


/** \brief Type signaling actual version of SW module */
typedef struct
{
    dma_MajorVersion_t Major; /**< Major version */
    dma_MinorVersion_t Minor; /**< Minor version */
    dma_PatchVersion_t Patch; /**< Patch version */
}   dma_ModuleVersion_t;


/** Function status enumeration */
typedef enum
{
    DMA_FUNCTION_INACTIVE = 0u, /**< Function status is inactive */
    DMA_FUNCTION_ACTIVE         /**< Function status is active   */
}   dma_FunctionState_t;


/** Enumeration used to signal request processing state */
typedef enum
{
    DMA_REQUEST_ERROR = 0u, /**< Processing request failed  */
    DMA_REQUEST_OK          /**< Processing request succeed */
}   dma_RequestState_t;


/** Flag states enumeration */
typedef enum
{
    DMA_FLAG_INACTIVE = 0u, /**< Inactive flag state */
    DMA_FLAG_ACTIVE         /**< Active flag state   */
}   dma_FlagState_t;


typedef void ( *dma_IsrCallback_t )( void );


/** Format used for peripheral address */
typedef uint32_t dma_PeriphAddr_t;


/** Format used for memory address */
typedef uint32_t dma_MemoryAddr_t;


/** DMA peripherals enumeration list */
typedef enum
{
    DMA_PERIPH_1 = 0, /**< DMA peripheral 1 identification */
    DMA_PERIPH_CNT
}   dma_PeriphId_t;


/** Enumeration of available transfer channels of DMA peripheral */
typedef enum
{
    DMA_CHANNEL_1 = 0u, /**< DMA channel 1 */
    DMA_CHANNEL_2,      /**< DMA channel 2 */
    DMA_CHANNEL_3,      /**< DMA channel 3 */
#if defined(DMA1_Channel4)
    DMA_CHANNEL_4,      /**< DMA channel 4 */
#endif
#if defined(DMA1_Channel5)
    DMA_CHANNEL_5,      /**< DMA channel 5 */
#endif
#if defined(DMA1_Channel6)
    DMA_CHANNEL_6,      /**< DMA channel 6 */
#endif
#if defined(DMA1_Channel7)
    DMA_CHANNEL_7,      /**< DMA channel 7 */
#endif
    DMA_CHANNEL_CNT
}   dma_ChannelId_t;


/** DMA data transfer direction enumeration */
typedef enum
{
    DMA_DIR_PERIPH_TO_MEMORY = LL_DMA_DIRECTION_PERIPH_TO_MEMORY, /**< Peripheral to memory direction */
    DMA_DIR_MEMORY_TO_PERIPH = LL_DMA_DIRECTION_MEMORY_TO_PERIPH, /**< Memory to peripheral direction */
    DMA_DIR_MEMORY_TO_MEMORY = LL_DMA_DIRECTION_MEMORY_TO_MEMORY  /**< Memory to memory direction     */
}   dma_Direction_t;


/** DMA data handling enumeration */
typedef enum
{
    DMA_TRANSFER_MODE_NORMAL   = LL_DMA_MODE_NORMAL,   /**< Normal transfer mode   */
    DMA_TRANSFER_MODE_CIRCULAR = LL_DMA_MODE_CIRCULAR, /**< Circular transfer mode */
}   dma_TransferMode_t;


/** Peripheral address increment options enumeration */
typedef enum
{
    DMA_PERIPH_ADDR_INCREMENT = LL_DMA_PERIPH_INCREMENT,  /**< Peripheral address will be incremented     */
    DMA_PERIPH_ADDR_STATIC    = LL_DMA_PERIPH_NOINCREMENT /**< Peripheral address will not be incremented */
}   dma_PeriphAddrInc_t;


/** Memory address increment options enumeration */
typedef enum
{
    DMA_MEMORY_ADDR_INCREMENT = LL_DMA_MEMORY_INCREMENT,  /**< Memory address will be incremented     */
    DMA_MEMORY_ADDR_STATIC    = LL_DMA_MEMORY_NOINCREMENT /**< Memory address will not be incremented */
}   dma_MemoryAddrInc_t;


/** Size of single transfer data block on memory side */
typedef enum
{
    DMA_TRANSFER_SIZE_8BIT = 0u, /**< Memory data transfer size : 8bits  */
    DMA_TRANSFER_SIZE_16BIT,     /**< Memory data transfer size : 16bits */
    DMA_TRANSFER_SIZE_32BIT,     /**< Memory data transfer size : 32bits */
    DMA_TRANSFER_SIZE_CNT        /**< Count of available options         */
}   dma_TransferSize_t;


/** Channel priority options enumeration */
typedef enum
{
    DMA_PRIORITY_LOW = 0u, /**< Priority level : Low       */
    DMA_PRIORITY_MEDIUM  , /**< Priority level : Medium    */
    DMA_PRIORITY_HIGH    , /**< Priority level : High      */
    DMA_PRIORITY_VERYHIGH, /**< Priority level : Very_High */
    DMA_PRIORITY_CNT       /**< Count of available options */
}   dma_Priority_t;


/** Representation of count of transfer through DMA */
typedef uint32_t dma_DataCount_t;


/**
 * \brief List of DMA request sources (DMAMUX1 request identification)
 *
 * Request of the peripheral is routed to the DMA channel by DMAMUX1. Requests of
 * peripherals not present on the selected MCU are excluded at compile time
 * (identifications of RM0490 Table 49, LL_DMAMUX_REQ_* of the STM32C0 LL driver).
 * \ref DMA_REQ_MEM2MEM selects no peripheral request (memory to memory
 * transfer or software triggered transfer).
 */
typedef enum
{
    DMA_REQ_MEM2MEM        = LL_DMAMUX_REQ_MEM2MEM,        /**< memory to memory transfer     */
    DMA_REQ_GENERATOR0     = LL_DMAMUX_REQ_GENERATOR0,     /**< DMAMUX request generator 0    */
    DMA_REQ_GENERATOR1     = LL_DMAMUX_REQ_GENERATOR1,     /**< DMAMUX request generator 1    */
    DMA_REQ_GENERATOR2     = LL_DMAMUX_REQ_GENERATOR2,     /**< DMAMUX request generator 2    */
    DMA_REQ_GENERATOR3     = LL_DMAMUX_REQ_GENERATOR3,     /**< DMAMUX request generator 3    */
    DMA_REQ_ADC1           = LL_DMAMUX_REQ_ADC1,           /**< DMAMUX ADC1 request           */
    DMA_REQ_I2C1_RX        = LL_DMAMUX_REQ_I2C1_RX,        /**< DMAMUX I2C1 RX request        */
    DMA_REQ_I2C1_TX        = LL_DMAMUX_REQ_I2C1_TX,        /**< DMAMUX I2C1 TX request        */
#if defined(I2C2)
    DMA_REQ_I2C2_RX        = LL_DMAMUX_REQ_I2C2_RX,        /**< DMAMUX I2C2 RX request        */
#endif /* I2C2 */
#if defined(I2C2)
    DMA_REQ_I2C2_TX        = LL_DMAMUX_REQ_I2C2_TX,        /**< DMAMUX I2C2 TX request        */
#endif /* I2C2 */
    DMA_REQ_SPI1_RX        = LL_DMAMUX_REQ_SPI1_RX,        /**< DMAMUX SPI1 RX request        */
    DMA_REQ_SPI1_TX        = LL_DMAMUX_REQ_SPI1_TX,        /**< DMAMUX SPI1 TX request        */
#if defined(SPI2)
    DMA_REQ_SPI2_RX        = LL_DMAMUX_REQ_SPI2_RX,        /**< DMAMUX SPI2 RX request        */
#endif /* SPI2 */
#if defined(SPI2)
    DMA_REQ_SPI2_TX        = LL_DMAMUX_REQ_SPI2_TX,        /**< DMAMUX SPI2 TX request        */
#endif /* SPI2 */
    DMA_REQ_TIM1_CH1       = LL_DMAMUX_REQ_TIM1_CH1,       /**< DMAMUX TIM1 CH1 request       */
    DMA_REQ_TIM1_CH2       = LL_DMAMUX_REQ_TIM1_CH2,       /**< DMAMUX TIM1 CH2 request       */
    DMA_REQ_TIM1_CH3       = LL_DMAMUX_REQ_TIM1_CH3,       /**< DMAMUX TIM1 CH3 request       */
    DMA_REQ_TIM1_CH4       = LL_DMAMUX_REQ_TIM1_CH4,       /**< DMAMUX TIM1 CH4 request       */
    DMA_REQ_TIM1_TRIG_COM  = LL_DMAMUX_REQ_TIM1_TRIG_COM,  /**< DMAMUX TIM1 TRIG COM request  */
    DMA_REQ_TIM1_UP        = LL_DMAMUX_REQ_TIM1_UP,        /**< DMAMUX TIM1 UP request        */
#if defined(TIM2)
    DMA_REQ_TIM2_CH1       = LL_DMAMUX_REQ_TIM2_CH1,       /**< DMAMUX TIM2 CH1 request       */
#endif /* TIM2 */
#if defined(TIM2)
    DMA_REQ_TIM2_CH2       = LL_DMAMUX_REQ_TIM2_CH2,       /**< DMAMUX TIM2 CH2 request       */
#endif /* TIM2 */
#if defined(TIM2)
    DMA_REQ_TIM2_CH3       = LL_DMAMUX_REQ_TIM2_CH3,       /**< DMAMUX TIM2 CH3 request       */
#endif /* TIM2 */
#if defined(TIM2)
    DMA_REQ_TIM2_CH4       = LL_DMAMUX_REQ_TIM2_CH4,       /**< DMAMUX TIM2 CH4 request       */
#endif /* TIM2 */
#if defined(TIM2)
    DMA_REQ_TIM2_TRIG      = LL_DMAMUX_REQ_TIM2_TRIG,      /**< DMAMUX TIM2 TRIG request      */
#endif /* TIM2 */
#if defined(TIM2)
    DMA_REQ_TIM2_UP        = LL_DMAMUX_REQ_TIM2_UP,        /**< DMAMUX TIM2 UP request        */
#endif /* TIM2 */
    DMA_REQ_TIM3_CH1       = LL_DMAMUX_REQ_TIM3_CH1,       /**< DMAMUX TIM3 CH1 request       */
    DMA_REQ_TIM3_CH2       = LL_DMAMUX_REQ_TIM3_CH2,       /**< DMAMUX TIM3 CH2 request       */
    DMA_REQ_TIM3_CH3       = LL_DMAMUX_REQ_TIM3_CH3,       /**< DMAMUX TIM3 CH3 request       */
    DMA_REQ_TIM3_CH4       = LL_DMAMUX_REQ_TIM3_CH4,       /**< DMAMUX TIM3 CH4 request       */
    DMA_REQ_TIM3_TRIG      = LL_DMAMUX_REQ_TIM3_TRIG,      /**< DMAMUX TIM3 TRIG request      */
    DMA_REQ_TIM3_UP        = LL_DMAMUX_REQ_TIM3_UP,        /**< DMAMUX TIM3 UP request        */
#if defined(TIM15)
    DMA_REQ_TIM15_CH1      = LL_DMAMUX_REQ_TIM15_CH1,      /**< DMAMUX TIM15 CH1 request      */
#endif /* TIM15 */
#if defined(TIM15)
    DMA_REQ_TIM15_CH2      = LL_DMAMUX_REQ_TIM15_CH2,      /**< DMAMUX TIM15 CH2 request      */
#endif /* TIM15 */
#if defined(TIM15)
    DMA_REQ_TIM15_TRIG_COM = LL_DMAMUX_REQ_TIM15_TRIG_COM, /**< DMAMUX TIM15 TRIG COM request */
#endif /* TIM15 */
#if defined(TIM15)
    DMA_REQ_TIM15_UP       = LL_DMAMUX_REQ_TIM15_UP,       /**< DMAMUX TIM15 UP request       */
#endif /* TIM15 */
    DMA_REQ_TIM16_CH1      = LL_DMAMUX_REQ_TIM16_CH1,      /**< DMAMUX TIM16 CH1 request      */
    DMA_REQ_TIM16_TRIG_COM = LL_DMAMUX_REQ_TIM16_TRIG_COM, /**< DMAMUX TIM16 TRIG COM request */
    DMA_REQ_TIM16_UP       = LL_DMAMUX_REQ_TIM16_UP,       /**< DMAMUX TIM16 UP request       */
    DMA_REQ_TIM17_CH1      = LL_DMAMUX_REQ_TIM17_CH1,      /**< DMAMUX TIM17 CH1 request      */
    DMA_REQ_TIM17_TRIG_COM = LL_DMAMUX_REQ_TIM17_TRIG_COM, /**< DMAMUX TIM17 TRIG COM request */
    DMA_REQ_TIM17_UP       = LL_DMAMUX_REQ_TIM17_UP,       /**< DMAMUX TIM17 UP request       */
    DMA_REQ_USART1_RX      = LL_DMAMUX_REQ_USART1_RX,      /**< DMAMUX USART1 RX request      */
    DMA_REQ_USART1_TX      = LL_DMAMUX_REQ_USART1_TX,      /**< DMAMUX USART1 TX request      */
    DMA_REQ_USART2_RX      = LL_DMAMUX_REQ_USART2_RX,      /**< DMAMUX USART2 RX request      */
    DMA_REQ_USART2_TX      = LL_DMAMUX_REQ_USART2_TX,      /**< DMAMUX USART2 TX request      */
#if defined(USART3)
    DMA_REQ_USART3_RX      = LL_DMAMUX_REQ_USART3_RX,      /**< DMAMUX USART3 RX request      */
#endif /* USART3 */
#if defined(USART3)
    DMA_REQ_USART3_TX      = LL_DMAMUX_REQ_USART3_TX,      /**< DMAMUX USART3 TX request      */
#endif /* USART3 */
#if defined(USART4)
    DMA_REQ_USART4_RX      = LL_DMAMUX_REQ_USART4_RX,      /**< DMAMUX USART4 RX request      */
#endif /* USART4 */
#if defined(USART4)
    DMA_REQ_USART4_TX      = LL_DMAMUX_REQ_USART4_TX,      /**< DMAMUX USART4 TX request      */
#endif /* USART4 */
}   dma_PeriphReqId_t;


/** DMA peripheral configuration structure */
typedef struct
{
    /** DMA peripheral. Is DMA1 (only DMA peripheral of STM32C0), a value of \ref dma_PeriphId_t */
    dma_PeriphId_t      DmaPeriphId;

    /** Configured DMA channel, a value of \ref dma_ChannelId_t */
    dma_ChannelId_t     DmaChannel;

    /** Transfer direction (memory to peripheral, memory to memory or peripheral to memory),
     *  a value of \ref dma_Direction_t */
    dma_Direction_t     Direction;

    /** Normal or circular operation mode, a value of \ref dma_TransferMode_t
     *  \note The circular mode cannot be used with the memory to memory transfer direction
     *        (the transfer is refused by \ref Dma_Set_TransferActive) */
    dma_TransferMode_t  TransferMode;

    /** Peripheral base address for DMA transfer or source base address in case of memory
     *  to memory transfer direction, 0 - 0xFFFFFFFF */
    dma_PeriphAddr_t    PeriphAddress;

    /** Memory base address for DMA transfer or destination base address in case of memory
     *  to memory transfer direction, 0 - 0xFFFFFFFF */
    dma_MemoryAddr_t    MemoryAddress;

    /** Peripheral (or source in case of memory to memory transfer direction) address
     *  increment, a value of \ref dma_PeriphAddrInc_t */
    dma_PeriphAddrInc_t PeriphAddrIncrement;

    /** Memory (or destination in case of memory to memory transfer direction) address
     *  increment, a value of \ref dma_MemoryAddrInc_t */
    dma_MemoryAddrInc_t MemoryAddrIncrement;

    /** Peripheral (or source in case of memory to memory transfer direction) data size
     *  (byte, half word, word), a value of \ref dma_TransferSize_t */
    dma_TransferSize_t  PeriphTransferSize;

    /** Memory (or destination in case of memory to memory transfer direction) data size
     *  (byte, half word, word), a value of \ref dma_TransferSize_t
     *  \note Size different from PeriphTransferSize is handled by the channel (data packing /
     *        unpacking - truncation or zero extension, RM0490) */
    dma_TransferSize_t  MemoryTransferSize;

    /** Number of data to transfer in data units (equal to the peripheral / source data size),
     *  0 - 65535 */
    dma_DataCount_t     DataCount;

    /** Peripheral request routed by DMAMUX1 to the channel, a value of \ref dma_PeriphReqId_t */
    dma_PeriphReqId_t   PeripheralReqId;

    /** Channel priority level, a value of \ref dma_Priority_t */
    dma_Priority_t      Priority;

    /** Pointer to callback executed with transfer complete interrupt */
    dma_IsrCallback_t   TransferCompleteCallback;

    /** Pointer to callback executed with half transfer interrupt */
    dma_IsrCallback_t   HalfTransferCallback;

    /** Pointer to callback executed with transfer error interrupt */
    dma_IsrCallback_t   TransferErrorCallback;

}   dma_ConfigStruct_t;

/* ========================== EXPORTED VARIABLES ============================ */

/* ========================= EXPORTED FUNCTIONS ============================= */


#endif /* DMA_DMA_TYPES_H */
